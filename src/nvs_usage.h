#pragma once
#include <stdint.h>
namespace nvs_usage {
constexpr unsigned max_namespaces=64;
struct Row {char name[16]{};uint32_t bytes=0,keys=0;};
struct Report {Row rows[max_namespaces]{};unsigned count=0,used=0,free=0,total=0;bool truncated=false,entry_stats=false;};
// Read-only metadata; never reads or displays actual key values.
bool snapshot(Report&);
}
