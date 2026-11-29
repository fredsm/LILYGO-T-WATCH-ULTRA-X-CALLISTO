#pragma once
// Persistent execution admission independent of presentation/layout profiles.
void tool_policy_load();
bool tool_policy_enabled(const char* reference);
bool tool_policy_protected(const char* reference);
bool tool_policy_set(const char* reference,bool enabled);
