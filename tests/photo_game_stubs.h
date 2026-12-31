// SPDX-License-Identifier: GPL-2.0-or-later
// gpu/shim/photo_game.h without a game, for the tests that link the GPU library. Inside extern "C".
void runtime_wipeout_restart_photo(void) {}
int runtime_wipeout_photo_settings(float*, int*) { return 0; }
float runtime_wipeout_photo_roll(void) { return 0; }
void runtime_wipeout_set_photo_roll(float) {}
int runtime_wipeout_photo_open() { return 0; }
int runtime_wipeout_photo_frames(int*) { return -1; }
int runtime_wipeout_photo_row() { return -1; }
int runtime_wipeout_reset_photo_settings() { return 0; }
const char* runtime_wipeout_photo_ship() { return nullptr; }
void runtime_wipeout_show_live(void) {}
int runtime_wipeout_photo_ship_place(float*) { return 0; }
int runtime_wipeout_racing() { return -1; }
void runtime_wipeout_set_photo_shutter(int) {}
float runtime_wipeout_photo_moment() { return 0; }
