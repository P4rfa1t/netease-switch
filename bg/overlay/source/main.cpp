#define TESLA_INIT_IMPL
#include <exception_wrap.hpp>
#include <tesla.hpp>

#include "ipc_client.hpp"

#include <array>
#include <cstdio>
#include <utility>

namespace {
using namespace ntv::bg;
using tsl::elm::List;
using tsl::elm::ListItem;
using tsl::elm::MiniListItem;

constexpr uint32_t kPageSize = 8;
constexpr uint64_t kPollNs = 250'000'000;
constexpr uint64_t kVolumeNs = 150'000'000;

std::string resultCode(Result rc) {
    char code[11];
    std::snprintf(code, sizeof(code), "0x%08X", rc);
    return code;
}

template <class Callback>
ListItem* action(List& list, const char* label, Callback callback) {
    auto* item = new ListItem(label);
    item->setClickListener([callback = std::move(callback)](u64 keys) {
        if ((keys & ALL_KEYS_MASK) != KEY_A) return false;
        callback();
        return true;
    });
    list.addItem(item);
    return item;
}

const char* modeText(PlayMode mode) {
    switch (mode) {
        case PlayMode::Sequential: return "顺序";
        case PlayMode::RepeatOne: return "单曲循环";
        case PlayMode::Shuffle: return "随机";
        case PlayMode::Heartbeat: return "心动";
    }
    return "";
}

const char* stateText(const BgStatus& status) {
    if (status.flags & Suspended) return "休眠";
    if (status.flags & Scanning) return "加载中";
    if (status.flags & Buffering) return "缓冲中";
    switch (status.state) {
        case State::Stopped: return status.flags & AudioOpen ? "释放音频中" : "已停止";
        case State::Starting: return "启动中";
        case State::Playing: return status.flags & OnlineTrack ? "在线播放" : "播放中";
        case State::Paused: return "已暂停";
    }
    return "";
}

const char* sourceText(const BgStatus& status) {
    return status.flags & SourceHandoff ? "交接队列" : "本地 MP3";
}

void showTitle(ListItem& item, const BgTrackInfo& track) {
    char title[100];
    std::string text(track.title[0] ? track.title : "曲目");
    if (track.artist[0]) text += std::string(" · ") + track.artist;
    copyUtf8(title, text);
    item.setText(title);
}

class QueueGui final : public tsl::Gui {
public:
    explicit QueueGui(IpcClient& ipc) : ipc_(ipc) {}

    tsl::elm::Element* createUI() override {
        frame_ = new tsl::elm::OverlayFrame("播放队列", "NetEase Music BG");
        list_ = new List();
        summary_ = new MiniListItem("正在读取队列…");
        list_->addItem(summary_);
        action(*list_, "上一页", [this] {
            if (first_ == 0 || !ipc_.connected()) return;
            first_ -= kPageSize;
            refreshRows();
        });
        action(*list_, "下一页", [this] {
            if (first_ + kPageSize >= status_.queue_count || !ipc_.connected()) return;
            first_ += kPageSize;
            refreshRows();
        });
        frame_->setContent(list_);
        return frame_;
    }

    void update() override {
        const uint64_t now = armGetSystemTick();
        if (now < poll_at_) return;
        poll_at_ = now + armNsToTicks(kPollNs);
        BgStatus current{};
        const Result rc = ipc_.status(current);
        if (R_FAILED(rc)) {
            frame_->setTitle("播放队列");
            summary_->setText(ipc_.connectionText());
            summary_->setValue("");
            status_ = {};
            first_ = 0;
            trimRows(0);
            return;
        }
        const bool changed = ipc_.connection() != connection_ || current.queue_revision != status_.queue_revision;
        const bool refresh = changed || current.queue_count != status_.queue_count || retry_rows_;
        if (changed || first_ >= current.queue_count) first_ = 0;
        connection_ = ipc_.connection();
        status_ = current;
        if (refresh) refreshRows();
        else updatePage();
    }

private:
    void select(uint32_t offset) {
        if (offset >= loaded_ || !ipc_.connected()) return;
        const Result rc = ipc_.control(Command::SelectTrack, first_ + offset, status_.queue_revision);
        if (R_SUCCEEDED(rc)) poll_at_ = 0;
        else summary_->setText(ipc_.errorText(rc));
    }

    void updatePage() {
        frame_->setTitle(sourceText(status_));
        const uint32_t count = status_.queue_count;
        if (count || (status_.flags & Scanning)) {
            summary_->setText(std::string(sourceText(status_)) + " · " + std::to_string(count) + " 首");
        } else {
            summary_->setText(status_.error[0] ? status_.error : "当前来源没有 MP3");
        }
        const uint32_t pages = (count + kPageSize - 1) / kPageSize;
        summary_->setValue(count ? std::to_string(first_ / kPageSize + 1) + "/" + std::to_string(pages) : "");
        for (uint32_t i = 0; i < loaded_; ++i) {
            const auto index = first_ + i;
            rows_[i]->setValue(index == status_.queue_index ? "当前" : std::to_string(index + 1));
        }
    }

    void refreshRows() {
        Result rc = 0;
        uint32_t loaded = 0;
        while (loaded < kPageSize && first_ + loaded < status_.queue_count) {
            BgTrackInfo track{};
            rc = ipc_.track(first_ + loaded, status_.queue_revision, track);
            if (R_FAILED(rc)) break;
            if (!rows_[loaded]) {
                rows_[loaded] = action(*list_, "曲目", [this, offset = loaded] { select(offset); });
            }
            showTitle(*rows_[loaded], track);
            ++loaded;
        }
        trimRows(loaded);
        updatePage();
        retry_rows_ = R_FAILED(rc);
        if (retry_rows_) summary_->setText(ipc_.errorText(rc));
    }

    void trimRows(uint32_t loaded) {
        for (uint32_t i = loaded; i < loaded_; ++i) {
            if (getFocusedElement() == rows_[i]) restoreFocus();
            removeFocus(rows_[i]);
            list_->removeItem(rows_[i]);
            rows_[i] = nullptr;
        }
        loaded_ = loaded;
    }

    IpcClient& ipc_;
    BgStatus status_{};
    tsl::elm::OverlayFrame* frame_ = nullptr;
    List* list_ = nullptr;
    ListItem* summary_ = nullptr;
    std::array<ListItem*, kPageSize> rows_{};
    uint32_t first_ = 0;
    uint32_t loaded_ = 0;
    uint64_t connection_ = 0;
    uint64_t poll_at_ = 0;
    bool retry_rows_ = false;
};

class PlayerGui final : public tsl::Gui {
public:
    explicit PlayerGui(IpcClient& ipc) : ipc_(ipc) {}

    tsl::elm::Element* createUI() override {
        frame_ = new tsl::elm::OverlayFrame("NetEase Music BG", "");
        auto* list = new List();
        title_ = new ListItem("正在连接后台服务…");
        progress_ = new MiniListItem("");
        message_ = new MiniListItem("");
        list->addItem(title_);
        list->addItem(progress_);
        list->addItem(message_);
        play_ = action(*list, "播放", [this] { send(Command::PlayPause); });
        play_->setValue("X");
        action(*list, "上一首", [this] { send(Command::Previous); })->setValue("L");
        action(*list, "下一首", [this] { send(Command::Next); })->setValue("R");
        action(*list, "播放队列", [this] { openQueue(); })->setValue("Y");
        volume_ = new tsl::elm::StepTrackBar("", 21, false, true, "后台音量", "%");
        volume_->setValueChangedListener([this](u16 step) {
            if (ipc_.connected()) pending_volume_ = step * 5;
        });
        list->addItem(volume_);
        mode_ = action(*list, "播放模式", [this] {
            send(Command::SetMode, (static_cast<uint32_t>(status_.play_mode) + 1) % 4);
        });
        source_ = action(*list, "切换来源", [this] {
            send(Command::SwitchSource, (status_.flags & SourceHandoff) ? 0 : 1);
        });
        action(*list, "重载交接队列", [this] { send(Command::ReloadHandoff); });
        action(*list, "重新扫描本地 MP3", [this] { send(Command::Rescan); });
        quality_ = action(*list, "音质（下首在线曲生效）", [this] {
            send(Command::SetOnlineQuality, (status_.flags & OnlineQualityHigh) ? 0 : 1);
        });
        action(*list, "停止并释放音频", [this] { send(Command::StopAndRelease); });
        service_ = action(*list, "启动后台服务", [this] { toggleService(); });
        boot2_ = action(*list, "开机自启", [this] { toggleBoot2(); });
        frame_->setContent(list);
        return frame_;
    }

    void update() override {
        if (first_frame_) {
            first_frame_ = false;
            return;
        }
        const uint64_t now = armGetSystemTick();
        if (pending_volume_ >= 0 && now >= volume_at_) {
            const auto volume = static_cast<uint32_t>(pending_volume_);
            pending_volume_ = -1;
            volume_at_ = now + armNsToTicks(kVolumeNs);
            if (volume != status_.volume_pct) send(Command::SetVolume, volume);
        }
        if (now < poll_at_) return;
        poll_at_ = now + armNsToTicks(kPollNs);
        BgStatus current{};
        const Result rc = ipc_.status(current);
        if (R_FAILED(rc)) {
            showDisconnected(now);
            updateServiceControls(now);
            return;
        }
        diag_at_ = 0;
        if (!status_.version || ((current.flags ^ status_.flags) & SourceHandoff)) {
            frame_->setSubtitle(sourceText(current));
        }
        if (current.queue_index == kNoTrack) {
            title_->setText("暂无曲目");
            retry_track_ = false;
        } else if (retry_track_ || ipc_.connection() != connection_ || current.queue_revision != status_.queue_revision ||
                   current.queue_index != status_.queue_index) {
            BgTrackInfo track{};
            retry_track_ = R_FAILED(ipc_.track(current.queue_index, current.queue_revision, track));
            if (retry_track_) {
                title_->setText(ipc_.connected() ? "正在读取曲目信息…" : ipc_.connectionText());
            } else {
                showTitle(*title_, track);
            }
        }
        connection_ = ipc_.connection();
        status_ = current;
        title_->setValue(stateText(status_));
        const auto elapsed = status_.elapsed_ms / 1000;
        const auto duration = status_.duration_ms / 1000;
        char progress[40];
        std::snprintf(progress, sizeof(progress), "%02u:%02u / %02u:%02u", elapsed / 60,
                      elapsed % 60, duration / 60, duration % 60);
        progress_->setText(progress);
        const auto position = status_.queue_index == kNoTrack ? 0 : status_.queue_index + 1;
        progress_->setValue(std::to_string(position) + "/" + std::to_string(status_.queue_count));
        if (now >= message_until_) message_->setText(status_.error);
        play_->setText(status_.state == State::Playing || status_.state == State::Starting ? "暂停" : "播放");
        mode_->setValue(modeText(status_.play_mode));
        quality_->setValue(status_.flags & OnlineQualityHigh ? "极高 320K" : "标准 128K");
        source_->setValue(status_.flags & SourceHandoff ? "本地 MP3" :
                          status_.flags & HandoffAvailable ? "交接队列" : "等待交接");
        if (pending_volume_ < 0) volume_->setProgress((status_.volume_pct + 2) / 5);
        updateServiceControls(now);
    }

    bool handleInput(u64 keysDown, u64 keysHeld, const HidTouchState&, HidAnalogStickState,
                     HidAnalogStickState) override {
        if (!ipc_.connected() || getFocusedElement() == volume_) return false;
        const u64 pressed = keysDown & ALL_KEYS_MASK;
        if (keysHeld & ALL_KEYS_MASK & ~pressed) return false;
        switch (pressed) {
            case KEY_X: send(Command::PlayPause); return true;
            case KEY_L: send(Command::Previous); return true;
            case KEY_R: send(Command::Next); return true;
            case KEY_Y: openQueue(); return true;
            default: return false;
        }
    }

private:
    void openQueue() {
        if (ipc_.connected()) tsl::changeTo<QueueGui>(ipc_);
    }

    void showDisconnected(uint64_t now) {
        if (status_.version) frame_->setSubtitle("");
        status_ = {};
        status_.queue_index = kNoTrack;
        pending_volume_ = -1;
        title_->setText(ipc_.connectionText());
        title_->setValue("");
        if (now >= diag_at_) {
            const auto diag = ipc_.readLastBootDiag();
            const auto space = diag.find(' ');
            progress_->setText(diag.substr(0, space));
            progress_->setValue(space == std::string::npos ? "" : diag.substr(space + 1));
            diag_at_ = now + armNsToTicks(1'000'000'000);
        }
        if (now >= message_until_) message_->setText("");
        source_->setValue("");
        play_->setText("播放");
        mode_->setValue("");
        quality_->setValue("");
        volume_->setProgress(0);
    }

    void updateServiceControls(uint64_t now) {
        if (now >= service_message_until_) {
            service_message_ = nullptr;
            service_->setValue("");
        }
        service_->setText(ipc_.connected() ? "关闭后台服务" : ipc_.stopping() ? "正在关闭后台服务…" :
                          service_message_ ? service_message_ : "启动后台服务");
        if (now >= boot2_at_) {
            boot2_->setText("开机自启");
            boot2_->setValue(ipc_.boot2Enabled() ? "已开启" : "已关闭");
            boot2_at_ = now + armNsToTicks(1'000'000'000);
        }
    }

    void toggleService() {
        if (ipc_.stopping()) return;
        if (ipc_.connected()) {
            service_message_ = nullptr;
            service_message_until_ = 0;
            pending_volume_ = -1;
            const Result rc = send(Command::Shutdown);
            if (R_FAILED(rc)) {
                service_message_ = "关闭后台服务失败";
                service_->setValue(resultCode(rc));
                service_message_until_ = armGetSystemTick() + armNsToTicks(3'000'000'000);
            }
            return;
        }
        Result rc = 0;
        switch (ipc_.launchSysmodule(rc)) {
            case LaunchOutcome::Started: service_message_ = "正在连接后台服务…"; break;
            case LaunchOutcome::AlreadyStarted: service_message_ = "后台已运行，正在重连…"; break;
            case LaunchOutcome::MissingPackage: service_message_ = "未安装 exefs.nsp"; break;
            case LaunchOutcome::Failed: service_message_ = "后台启动失败"; break;
        }
        const auto code = R_FAILED(rc) ? resultCode(rc) : "";
        service_->setText(service_message_);
        service_->setValue(code);
        const auto now = armGetSystemTick();
        service_message_until_ = now + armNsToTicks(3'000'000'000);
        feedback(std::string(service_message_) + (code.empty() ? "" : " " + code));
        poll_at_ = 0;
        diag_at_ = 0;
    }

    void toggleBoot2() {
        const Result rc = ipc_.setBoot2Enabled(!ipc_.boot2Enabled());
        if (R_SUCCEEDED(rc)) {
            boot2_at_ = 0;
        } else {
            boot2_->setText("开机自启设置失败");
            boot2_->setValue(resultCode(rc));
            boot2_at_ = armGetSystemTick() + armNsToTicks(3'000'000'000);
        }
        poll_at_ = 0;
    }

    void feedback(const std::string& text) {
        message_->setText(text);
        message_until_ = armGetSystemTick() + armNsToTicks(3'000'000'000);
    }

    Result send(Command command, uint32_t value = 0) {
        if (!ipc_.connected()) {
            feedback(ipc_.connectionText());
            return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
        }
        const Result rc = ipc_.control(command, value);
        if (R_FAILED(rc)) feedback(ipc_.errorText(rc));
        else message_until_ = 0;
        poll_at_ = 0;
        return rc;
    }

    IpcClient& ipc_;
    BgStatus status_{};
    uint64_t connection_ = 0;
    uint64_t poll_at_ = 0;
    uint64_t volume_at_ = 0;
    uint64_t diag_at_ = 0;
    uint64_t boot2_at_ = 0;
    uint64_t message_until_ = 0;
    uint64_t service_message_until_ = 0;
    const char* service_message_ = nullptr;
    int pending_volume_ = -1;
    bool first_frame_ = true;
    bool retry_track_ = false;
    tsl::elm::OverlayFrame* frame_ = nullptr;
    ListItem* title_ = nullptr;
    ListItem* source_ = nullptr;
    ListItem* progress_ = nullptr;
    ListItem* message_ = nullptr;
    ListItem* play_ = nullptr;
    ListItem* mode_ = nullptr;
    ListItem* quality_ = nullptr;
    ListItem* service_ = nullptr;
    ListItem* boot2_ = nullptr;
    tsl::elm::StepTrackBar* volume_ = nullptr;
};

class NeteaseOverlay final : public tsl::Overlay {
public:
    void onShow() override { ipc_.show(); }
    void onHide() override { ipc_.hide(); }
    void exitServices() override { ipc_.hide(); }

    std::unique_ptr<tsl::Gui> loadInitialGui() override { return initially<PlayerGui>(ipc_); }

private:
    IpcClient ipc_;
};

} // namespace

int main(int argc, char** argv) { return tsl::loop<NeteaseOverlay>(argc, argv); }
