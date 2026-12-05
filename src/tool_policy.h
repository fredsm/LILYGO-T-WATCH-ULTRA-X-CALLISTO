#pragma once
// Persistent execution admission independent of presentation/layout profiles.
void tool_policy_load();
// Local saved selection, even when a parent folder is disabled.
bool tool_policy_configured_enabled(const char* reference);
// Effective admission includes the parent folder policy.
bool tool_policy_enabled(const char* reference);
bool tool_policy_protected(const char* reference);
bool tool_policy_set(const char* reference,bool enabled);
