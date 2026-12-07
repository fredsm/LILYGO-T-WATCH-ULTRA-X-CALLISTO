#pragma once
#include <stddef.h>
// Persistent execution admission independent of presentation/layout profiles.
void tool_policy_load();
// Local saved selection, even when a parent folder is disabled.
bool tool_policy_configured_enabled(const char* reference);
// Effective admission includes the parent folder policy.
bool tool_policy_enabled(const char* reference);
bool tool_policy_protected(const char* reference);
bool tool_policy_set(const char* reference,bool enabled);

// Apply a reviewed draft as one persisted transaction. No runtime change or
// tool stop occurs unless every selection is valid and the write succeeds.
struct ToolPolicyChange {const char* reference;bool expected;bool enabled;};
enum class ToolPolicyApplyResult {Ok,Invalid,Conflict,SaveFailed};
ToolPolicyApplyResult tool_policy_apply(const ToolPolicyChange* changes,size_t count);
