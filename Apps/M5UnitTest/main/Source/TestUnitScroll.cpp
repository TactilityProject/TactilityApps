#include "TestUnitScroll.h"
#include "M5UnitTest.h"
#include "GroveLookup.h"
#include "UiScale.h"
#include <tactility/device.h>
#include <lvgl_window_manager/window_manager.h>
#include <lvgl/fonts.h>

namespace {

void selectIfNeeded(TestUnitScroll* self) {
    if (self->usingPaHub_ && self->hub_.isPresent() &&
        self->channel_ != UnitPaHub::NO_CHANNEL) {
        self->hub_.select(self->channel_);
    }
}

void update(TestUnitScroll* self) {
    selectIfNeeded(self);
    if (!self->unit_.isPresent()) return;
    self->counter_ -= self->unit_.readDelta();
    lv_label_set_text_fmt(self->lblCounter_, "Counter: %ld", (long)self->counter_);
    lv_label_set_text_fmt(self->lblButton_, "Button: %s", self->unit_.isPressed() ? "PRESSED" : "released");
}

void updateLedFromSliders(TestUnitScroll* self) {
    selectIfNeeded(self);
    if (!self->unit_.isPresent()) return;
    uint32_t r = (uint32_t)lv_slider_get_value(self->sliderR_);
    uint32_t g = (uint32_t)lv_slider_get_value(self->sliderG_);
    uint32_t b = (uint32_t)lv_slider_get_value(self->sliderB_);
    uint32_t rgb = (r << 16) | (g << 8) | b;
    self->unit_.setLed(rgb);
    lv_label_set_text_fmt(self->lblLed_, "LED: #%06lX", (unsigned long)rgb);
}

void onTimer(lv_timer_t* t) {
    auto* self = static_cast<TestUnitScroll*>(lv_timer_get_user_data(t));
    if (window_manager_get_state(self->app_->window) != WINDOW_STATE_GRANTED) return;
    update(self);
}

void onSliderChanged(lv_event_t* e) {
    updateLedFromSliders(static_cast<TestUnitScroll*>(lv_event_get_user_data(e)));
}

} // namespace

void testUnitScrollStart(TestUnitScroll* self, lv_obj_t* parent, Context* app) {
    self->app_ = app;

    testViewCreateToolbar(parent, app, "Scroll");
    testViewCreateBanner(parent, "Scroll", "I2C", COLOR_I2C);

    lv_obj_t* cont = lv_obj_create(parent);
    lv_obj_set_width(cont, LV_PCT(100));
    lv_obj_set_flex_grow(cont, 1);
    lv_obj_set_layout(cont, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(cont, uiPad(), 0);
    lv_obj_set_style_pad_row(cont, uiRowGap(), 0);
    lv_obj_set_style_bg_opa(cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(cont, 0, 0);

    const lv_font_t* fnt = lvgl_get_text_font(uiFont());

    self->lblCounter_ = lv_label_create(cont);
    lv_obj_set_style_text_font(self->lblCounter_, lvgl_get_text_font(uiW() < 200 ? FONT_SIZE_DEFAULT : FONT_SIZE_LARGE), 0);

    self->lblButton_ = lv_label_create(cont);
    lv_obj_set_style_text_font(self->lblButton_, fnt, 0);

    self->lblLed_ = lv_label_create(cont);
    lv_obj_set_style_text_font(self->lblLed_, fnt, 0);

    // RGB sliders
    auto makeSlider = [&](const char* name) -> lv_obj_t* {
        lv_obj_t* row = lv_obj_create(cont);
        lv_obj_set_width(row, LV_PCT(100));
        lv_obj_set_height(row, LV_SIZE_CONTENT);
        lv_obj_set_layout(row, LV_LAYOUT_FLEX);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_all(row, 0, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_t* lbl = lv_label_create(row);
        lv_label_set_text(lbl, name);
        lv_obj_set_style_text_font(lbl, fnt, 0);
        lv_obj_set_width(lbl, LV_SIZE_CONTENT);
        lv_obj_t* sl = lv_slider_create(row);
        lv_slider_set_range(sl, 0, 255);
        lv_slider_set_value(sl, 0, LV_ANIM_OFF);
        lv_obj_set_flex_grow(sl, 1);
        lv_obj_add_event_cb(sl, onSliderChanged, LV_EVENT_VALUE_CHANGED, self);
        return sl;
    };
    self->sliderR_ = makeSlider("R");
    self->sliderG_ = makeSlider("G");
    self->sliderB_ = makeSlider("B");
    lv_label_set_text(self->lblLed_, "LED: #000000");

    tt::DeviceRef i2c = findGroveI2cDevice();
    if (!i2c) {
        lv_label_set_text(self->lblCounter_, "grove0_i2c not found");
        return;
    }

    bool found = false;
    self->usingPaHub_ = false;
    self->channel_    = UnitPaHub::NO_CHANNEL;

    // PaHub first. If an earlier test left a channel selected, a direct probe
    // can latch onto the unit through the mux but then lose it when the next
    // test changes channels.
    if (self->hub_.begin(i2c)) {
        for (uint8_t ch = 0; ch < UnitPaHub::NUM_CHANNELS && !found; ch++) {
            if (!self->hub_.select(ch)) continue;
            if (self->unit_.begin(i2c)) {
                self->usingPaHub_ = true;
                self->channel_    = ch;
                found = true;
            }
        }
        if (!found) self->hub_.deselect();
    }
    if (!found && self->unit_.begin(i2c)) {
        self->usingPaHub_ = false;
        self->channel_    = UnitPaHub::NO_CHANNEL;
        found = true;
    }

    if (!found) {
        lv_label_set_text(self->lblCounter_, "Scroll not found");
        return;
    }

    self->timer_ = lv_timer_create(onTimer, 50, self);
    update(self);
}

void testUnitScrollStop(TestUnitScroll* self) {
    if (self->timer_) { lv_timer_delete(self->timer_); self->timer_ = nullptr; }
    selectIfNeeded(self);
    if (self->unit_.isPresent()) self->unit_.setLed(0x000000);
    if (self->usingPaHub_ && self->hub_.isPresent()) self->hub_.deselect();
    self->usingPaHub_ = false;
    self->channel_    = UnitPaHub::NO_CHANNEL;
    self->lblCounter_ = self->lblButton_ = self->lblLed_ = nullptr;
    self->sliderR_ = self->sliderG_ = self->sliderB_ = nullptr;
}
