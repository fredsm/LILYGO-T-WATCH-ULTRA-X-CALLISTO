#pragma once

// Task manager: lists the power-hungry subsystems that are currently RUNNING
// (radios, scanners, detectors, portals…) and lets you kill them one-by-one or
// all at once to save battery. Opening it does nothing but read state.
void task_manager_show();
void task_manager_create();
bool task_manager_is_active();

unsigned task_manager_count();
const char* task_manager_name(unsigned i);
bool task_manager_running(unsigned i);
bool task_manager_stop(unsigned i);

bool task_manager_disconnects_panel(unsigned i);
void task_manager_stop_all(bool preserve_transport=false);
bool task_manager_radios_off();
bool task_manager_cancel_confirmation();
