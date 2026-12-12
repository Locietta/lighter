#include "debug.h"

#include <cstdint>
#include <format>
#include <iterator>
#include <string>
#include <string_view>

#include <lighter/async/runtime/walk.h>

namespace lighter {

static std::string_view label_of(AsyncNode::NodeKind value) {
    using enum AsyncNode::NodeKind;
    switch (value) {
        case TASK: return "TASK";
        case MUTEX_WAITER: return "MUTEX_WAITER";
        case EVENT_WAITER: return "EVENT_WAITER";
        case WHEN_ALL: return "WHEN_ALL";
        case WHEN_ANY: return "WHEN_ANY";
        case TASK_GROUP: return "TASK_GROUP";
        case SYSTEM_IO: return "SYSTEM_IO";
    }
    return "Unknown";
}

static std::string_view label_of(AsyncNode::State value) {
    using enum AsyncNode::State;
    switch (value) {
        case PENDING: return "PENDING";
        case RUNNING: return "RUNNING";
        case CANCELLED: return "CANCELLED";
        case FINISHED: return "FINISHED";
        case FAILED: return "FAILED";
    }
    return "Unknown";
}

static std::string_view label_of(SyncPrimitive::Kind value) {
    using enum SyncPrimitive::Kind;
    switch (value) {
        case MUTEX: return "MUTEX";
        case EVENT: return "EVENT";
        case SEMAPHORE: return "SEMAPHORE";
        case CONDITION_VARIABLE: return "CONDITION_VARIABLE";
    }
    return "Unknown";
}

static std::string node_id(const void *node) { return std::format("n{:x}", reinterpret_cast<std::uintptr_t>(node)); }

static std::string_view basename(const char *path) {
    if (!path || path[0] == '\0') {
        return {};
    }
    std::string_view sv(path);
    auto pos = sv.find_last_of(R"(/\)");
    return pos != std::string_view::npos ? sv.substr(pos + 1) : sv;
}

static void emit_async_node(const AsyncNode *node, std::string &out) {
    auto file = basename(node->location.file_name());
    std::string label;
    if (!file.empty()) {
        label = std::format(R"({}
{}
{}:{})",
                            label_of(node->kind), label_of(node->state), file, node->location.line());
    } else {
        label = std::format(R"({}
{})",
                            label_of(node->kind), label_of(node->state));
    }

    std::string_view shape = "box";
    std::string_view color = "white";

    if (node->is_task_frame()) {
        switch (node->state) {
            case AsyncNode::RUNNING: color = R"("#90EE90")"; break;
            case AsyncNode::FINISHED: color = R"("#D3D3D3")"; break;
            case AsyncNode::CANCELLED: color = R"("#FFB6C1")"; break;
            case AsyncNode::FAILED: color = R"("#FFA07A")"; break;
            default: break;
        }
    } else if (node->is_aggregate_op()) {
        shape = "diamond";
        color = R"("#D8BFD8")";
    } else if (node->kind == AsyncNode::NodeKind::SYSTEM_IO) {
        color = R"("#FFFFE0")";
    } else if (node->is_wait_node()) {
        color = R"("#FFDAB9")";
    }

    std::format_to(std::back_inserter(out),
                   R"(  {} [label="{}", shape={}, style=filled, fillcolor={}];
)",
                   node_id(node), label, shape, color);
}

static void emit_sync_node(const SyncPrimitive *resource, std::string &out) {
    auto file = basename(resource->location.file_name());
    std::string label;
    if (!file.empty()) {
        label = std::format(R"({}
{}:{})",
                            label_of(resource->kind), file, resource->location.line());
    } else {
        label = std::format("{}", label_of(resource->kind));
    }

    std::format_to(std::back_inserter(out),
                   R"(  {} [label="{}", shape=ellipse, style=filled, fillcolor="{}"];
)",
                   node_id(resource), label, "#ADD8E6");
}

struct DotEmitter : AsyncVisitor<DotEmitter> {
    std::string out;

    bool visit_task(const TaskFrame &node) {
        emit_async_node(&node, out);
        return true;
    }

    bool visit_wait_node(const WaitNode &node) {
        emit_async_node(&node, out);
        return true;
    }

    bool visit_aggregate(const AggregateOp &node) {
        emit_async_node(&node, out);
        return true;
    }

    bool visit_io(const IoOp &node) {
        emit_async_node(&node, out);
        return true;
    }

    bool visit_sync(const SyncPrimitive &resource) {
        emit_sync_node(&resource, out);
        return true;
    }

    void visit_edge(const void *from, const void *to) {
        std::format_to(std::back_inserter(out),
                       R"(  {} -> {};
)",
                       node_id(from), node_id(to));
    }
};

std::string dump_dot(const AsyncNode &root) {
    const auto *node = &root;
    while (auto *p = get_parent(*node)) {
        node = p;
    }

    DotEmitter emitter;
    emitter.out += R"(digraph async_graph {
)";
    emitter.out += R"(  rankdir=TB;
)";
    emitter.out += R"(  node [fontname="Helvetica", fontsize=10];
)";

    emitter.walk_node(*node);

    emitter.out += R"(}
)";
    return std::move(emitter.out);
}

} // namespace lighter
