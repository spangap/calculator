/**
 * calculator_app.h — the Calculator launcher app on the device screen: Basic,
 * Scientific and Programmer modes over the calc engine (calc_engine.h).
 */
#pragma once

#include "lcd_app.h"

class CalculatorApp : public LcdApp {
public:
    CalculatorApp();

    void onCreate(lv_obj_t* root) override;
    void onShow() override;
    bool onBack() override;
    void onClose() override;
};
