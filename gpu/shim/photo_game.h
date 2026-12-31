// SPDX-License-Identifier: GPL-2.0-or-later
// What src/probe.c knows of WipEout's photo mode and pause; each is explained there. It includes this
// too, so that both sides agree.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

int runtime_wipeout_paused(void);
int runtime_wipeout_racing(void);
int runtime_wipeout_photo_open(void);
int runtime_wipeout_photo_frames(int* all);
float runtime_wipeout_photo_moment(void);
int runtime_wipeout_photo_row(void);
int runtime_wipeout_photo_settings(float values[5], int choices[4]);
int runtime_wipeout_reset_photo_settings(void);
const char* runtime_wipeout_photo_ship(void);
float runtime_wipeout_photo_roll(void);
int runtime_wipeout_photo_ship_place(float place[3]);
void runtime_wipeout_set_photo_roll(float degrees);
void runtime_wipeout_set_photo_shutter(int percent);
void runtime_wipeout_restart_photo(void);
void runtime_wipeout_show_live(void);

#ifdef __cplusplus
}
#endif
