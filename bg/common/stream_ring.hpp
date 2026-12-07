#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>
#ifdef __SWITCH__
#include <switch.h>
#else
#include <chrono>
#include <condition_variable>
#endif

namespace ntv::bg {

class StreamSource {
public:
    virtual std::size_t readExact(void* out, std::size_t wanted, const std::atomic<bool>& cancelled) = 0;
    virtual bool failed() = 0;
protected:
    ~StreamSource() = default;
};

namespace detail {
#ifdef __SWITCH__
class StreamMutex {
public:
    void lock() { mutexLock(&value); }
    void unlock() { mutexUnlock(&value); }
    Mutex value{};
};
class StreamCondition {
public:
    void wait(std::unique_lock<StreamMutex>& lock) { condvarWaitTimeout(&value_, &lock.mutex()->value, 20'000'000); }
    void notify_all() { condvarWakeAll(&value_); }
private:
    CondVar value_{};
};
#else
using StreamMutex = std::mutex;
class StreamCondition {
public:
    void wait(std::unique_lock<StreamMutex>& lock) { value_.wait_for(lock, std::chrono::milliseconds(20)); }
    void notify_all() { value_.notify_all(); }
private:
    std::condition_variable value_;
};
#endif
} // namespace detail

template <std::size_t Capacity>
class StreamingByteRing final : public StreamSource {
    static_assert(Capacity > 0);
public:
    // Reset only after both producer and consumer have left the previous stream.
    void reset() {
        const std::lock_guard lock(mutex_);
        head_ = size_ = 0;
        ended_ = error_ = false;
    }

    bool write(const void* data, std::size_t length, const std::atomic<bool>& cancelled) {
        const auto* input = static_cast<const unsigned char*>(data);
        std::unique_lock lock(mutex_);
        while (length) {
            if (ended_ || cancelled.load()) return false;
            if (size_ == Capacity) {
                changed_.wait(lock);
                continue;
            }
            const auto tail = (head_ + size_) % Capacity;
            const auto count = std::min({length, Capacity - size_, Capacity - tail});
            std::memcpy(bytes_.data() + tail, input, count);
            size_ += count;
            input += count;
            length -= count;
            changed_.notify_all();
        }
        return true;
    }

    std::size_t readExact(void* out, std::size_t wanted, const std::atomic<bool>& cancelled) override {
        auto* output = static_cast<unsigned char*>(out);
        std::size_t read = 0;
        std::unique_lock lock(mutex_);
        while (read < wanted && !cancelled.load()) {
            if (!size_) {
                if (ended_) break;
                changed_.wait(lock);
                continue;
            }
            const auto count = std::min({wanted - read, size_, Capacity - head_});
            std::memcpy(output + read, bytes_.data() + head_, count);
            head_ = (head_ + count) % Capacity;
            size_ -= count;
            read += count;
            changed_.notify_all();
        }
        return read;
    }

    bool waitPrebuffer(std::size_t bytes, const std::atomic<bool>& cancelled) {
        std::unique_lock lock(mutex_);
        bytes = std::min(bytes, Capacity);
        while (size_ < bytes && !ended_ && !cancelled.load()) changed_.wait(lock);
        return size_ != 0 && !error_ && !cancelled.load();
    }

    void finish(bool error) {
        const std::lock_guard lock(mutex_);
        ended_ = true;
        error_ = error;
        changed_.notify_all();
    }

    // Call after publishing cancellation to wake both sides without waiting for the timeout.
    void wake() {
        const std::lock_guard lock(mutex_);
        changed_.notify_all();
    }

    bool failed() override {
        const std::lock_guard lock(mutex_);
        return error_;
    }

private:
    detail::StreamMutex mutex_;
    detail::StreamCondition changed_;
    std::array<unsigned char, Capacity> bytes_{};
    std::size_t head_ = 0;
    std::size_t size_ = 0;
    bool ended_ = false;
    bool error_ = false;
};

} // namespace ntv::bg
