#pragma once
#include "package.h"
#include <twatch/ui.h>
#include <array>
namespace twatch::addons::ui {
constexpr size_t max_document=16384;
constexpr unsigned max_nodes=48,max_screens=8,max_id=32;
constexpr uint8_t no_node=255;
enum class Op:uint8_t { None, SetText, SetValue, CopyText, ShowValue, Navigate, Back, Exit, ReadBattery, ReadCpu, ReadUtc };
struct Action {
    Op op=Op::None;
    uint8_t target=no_node;
    tw_text text{};
    int32_t value=0;
};
struct Node {
    std::string id;
    tw_widget_spec spec{};
    uint8_t parent=no_node,screen=no_node;
    // click, change, submit; only appropriate event kinds allowed.
    std::array<Action,3> actions{};
};
struct Document {
    std::vector<Node> nodes;
    uint8_t start=no_node;
};
// A strict bounded schema parser. No LVGL, runtime, filesystem or callbacks.
Result parse(std::string_view json,Document& out);
}
