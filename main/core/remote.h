#pragma once
#include <stdbool.h>
// K85RC1: ESP-NOW remote control: a "target" stick takes the A / B buttons from a "controller" stick.
void k85_remote_start(void);     // boot: starts the target receiver when it was switched on
void k85_remote_poll(void);      // called from k85_input_update(): applies the received buttons, cheap when the target is off
void k85_remote_pause(void);     // Messenger / games take the radio: the target receiver steps aside
void k85_remote_resume(void);
void k85_remote_menu(void);      // Settings -> Remote
bool k85_remote_target_on(void);
bool k85_msg_set_password(void); // defined in messenger.cpp