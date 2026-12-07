#include "app.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "util.hpp"

namespace ntv {
namespace {

constexpr int disc_slide_distance = 216;
constexpr double disc_slide_seconds = 0.20;

void rotate(lv_obj_t *image, double degrees) {
    const int angle = (static_cast<int>(std::lround(degrees * 10)) + 3600) % 3600;
    if (lv_image_get_rotation(image) != angle) lv_image_set_rotation(image, angle);
}

void positionDisc(const LvDiscGroup &group, double offset, double angle, double opacity) {
    const int x = static_cast<int>(std::lround(offset));
    const auto opa = static_cast<lv_opa_t>(std::lround(LV_OPA_COVER * opacity));
    if (lv_obj_get_style_x(group.box, LV_PART_MAIN) != x) lv_obj_set_x(group.box, x);
    if (lv_obj_get_style_opa(group.box, LV_PART_MAIN) != opa) lv_obj_set_style_opa(group.box, opa, LV_PART_MAIN);
    rotate(group.disc.image, angle);
    rotate(group.cover, angle);
}

} // namespace

LvDiscGroup App::buildDiscGroup(const std::string &url) {
    const bool immersive = settings_.player_style == static_cast<int>(PlayerStyle::Immersive);
    const auto stage = immersive ? layout::immersive_stage : layout::vinyl_stage;
    const auto disc = immersive ? layout::disc_immersive : layout::disc_vinyl;
    const auto art = immersive ? layout::disc_immersive_cover : layout::disc_vinyl_cover;
    LvDiscGroup group;
    group.box = tv::panel(view_.disc_stage, {0, 0, stage.w, stage.h}, 0, tv::bg, LV_OPA_TRANSP);
    group.disc.image = lv_image_create(group.box);
    lv_obj_remove_flag(group.disc.image, LV_OBJ_FLAG_CLICKABLE);
    tv::place(group.disc.image, tv::relative(disc, stage));
    lv_image_set_inner_align(group.disc.image, LV_IMAGE_ALIGN_CENTER);
    lv_image_set_antialias(group.disc.image, true);
    setIcon(group.disc, "disc");
    lv_image_set_scale(group.disc.image, (disc.w * LV_SCALE_NONE + 256) / 512);
    group.cover = makeArtwork(group.box, tv::relative(art, stage), url, 640, LV_RADIUS_CIRCLE);
    const SDL_Rect spindle{disc.x + disc.w / 2 - 6, disc.y + disc.h / 2 - 6, 12, 12};
    tv::panel(group.box, tv::relative(spindle, stage), LV_RADIUS_CIRCLE, 0x211d24);
    return group;
}

void App::clearDiscMotion() {
    if (view_.outgoing_disc.box) {
        lv_obj_delete(view_.outgoing_disc.box);
        view_.outgoing_disc = {};
    }
    disc_motion_ = {};
}

void App::beginDiscChange(uint64_t serial, int direction) {
    if (screen_off_ || screen_ != Screen::Player || !playing_id_ || !view_.disc.box) return;
    const bool carrying = disc_motion_.phase == DiscPhase::Drag || disc_motion_.phase == DiscPhase::Return ||
                          disc_motion_.phase == DiscPhase::Pending;
    const double offset = carrying ? disc_motion_.offset : 0;
    const double tilt = carrying ? disc_motion_.tilt : 0;
    const bool arm_lifting = disc_motion_.phase == DiscPhase::Drag ||
                             (disc_motion_.phase == DiscPhase::Pending && disc_motion_.serial == 0);
    const double at = arm_lifting ? disc_motion_.at : clockSeconds();
    clearDiscMotion();
    disc_motion_ = {DiscPhase::Pending, serial, direction, at, offset, tilt, 0};
}

void App::commitDiscChange(uint64_t serial, const std::string &url, double now) {
    const auto old_override = std::exchange(disc_failed_cover_, std::nullopt);
    disc_fallback_.reset();
    if (disc_motion_.phase != DiscPhase::Pending || disc_motion_.serial != serial) return;
    if (!view_.disc.box || screen_off_ || screen_ != Screen::Player) {
        clearDiscMotion();
        return;
    }
    view_.outgoing_disc = std::move(view_.disc);
    view_.disc = buildDiscGroup(url);
    lv_obj_move_foreground(view_.arm.image);
    disc_fallback_ = DiscFallback{old_override ? *old_override : cover_url_, disc_angle_, disc_motion_.direction};
    disc_motion_.phase = DiscPhase::Slide;
    disc_motion_.at = std::max(now, disc_motion_.at + 0.10);
    disc_motion_.old_angle = disc_angle_;
}

void App::failDiscChange(uint64_t serial, double now) {
    if (disc_motion_.phase != DiscPhase::Pending || disc_motion_.serial != serial) return;
    disc_motion_.phase = DiscPhase::Return;
    disc_motion_.at = now;
}

void App::restoreDiscAfterStreamError(double now) {
    if (!disc_fallback_) return;
    auto fallback = std::move(*disc_fallback_);
    disc_fallback_.reset();
    disc_failed_cover_ = std::move(fallback.url);
    disc_angle_ = fallback.angle;
    if (screen_off_ || screen_ != Screen::Player || !view_.disc.box) return;
    if (disc_motion_.phase == DiscPhase::Pending || disc_motion_.phase == DiscPhase::Drag) return;

    const int shift = -fallback.direction * disc_slide_distance;
    double offset = shift;
    double opacity = 0;
    double tilt = 0;
    if (disc_motion_.phase == DiscPhase::Slide && view_.outgoing_disc.box) {
        const double progress = playback::ease((now - disc_motion_.at) / disc_slide_seconds);
        offset = disc_motion_.offset + progress * (shift - disc_motion_.offset);
        opacity = 1 - progress;
        tilt = disc_motion_.tilt * opacity;
        lv_obj_delete(view_.disc.box);
        view_.disc = std::exchange(view_.outgoing_disc, {});
    }
    clearDiscMotion();
    disc_motion_.phase = DiscPhase::Return;
    disc_motion_.at = now;
    disc_motion_.offset = offset;
    disc_motion_.tilt = tilt;
    disc_motion_.opacity = opacity;
}

void App::syncDiscGroups(double now) {
    const auto &motion = disc_motion_;
    switch (motion.phase) {
    case DiscPhase::Slide: {
        const double linear = (now - motion.at) / disc_slide_seconds;
        if (!view_.outgoing_disc.box || linear >= 1) {
            clearDiscMotion();
            break;
        }
        const double progress = playback::ease(linear);
        const double shift = -motion.direction * disc_slide_distance;
        positionDisc(view_.outgoing_disc, motion.offset + progress * (shift - motion.offset),
                     motion.old_angle + motion.tilt * (1 - progress), 1 - progress);
        positionDisc(view_.disc, -shift * (1 - progress), disc_angle_, progress);
        return;
    }
    case DiscPhase::Return: {
        const double t = std::clamp((now - motion.at) / 0.18, 0.0, 1.0);
        if (t == 1) {
            clearDiscMotion();
            break;
        }
        const double spring = (1 - t) * (1 - t) * std::cos(t * 4.5);
        const double opacity = motion.opacity + (1 - motion.opacity) * playback::ease(t);
        positionDisc(view_.disc, motion.offset * spring, disc_angle_ + motion.tilt * spring, opacity);
        return;
    }
    case DiscPhase::Drag:
    case DiscPhase::Pending:
        positionDisc(view_.disc, motion.offset, disc_angle_ + motion.tilt, 1);
        return;
    case DiscPhase::Rest:
        break;
    }
    positionDisc(view_.disc, 0, disc_angle_, 1);
}

} // namespace ntv
