#pragma once

namespace stm32f407 {

bool initialize_system_clock();
void initialize_board();
void toggle_green_led();
void set_orange_led(bool on);
void set_red_led(bool on);
void set_blue_led(bool on);
bool read_user_button();
[[noreturn]] void halt();

} // namespace stm32f407
