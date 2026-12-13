module lighter.async;

import loia.core;
import loia.text;

namespace lighter {

namespace {

loia::StrView label_of(AsyncNode::NodeKind value) noexcept {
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

loia::StrView label_of(AsyncNode::State value) noexcept {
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

loia::StrView label_of(SyncPrimitive::Kind value) noexcept {
    using enum SyncPrimitive::Kind;
    switch (value) {
        case MUTEX: return "MUTEX";
        case EVENT: return "EVENT";
        case SEMAPHORE: return "SEMAPHORE";
        case CONDITION_VARIABLE: return "CONDITION_VARIABLE";
    }
    return "Unknown";
}

loia::String node_id(const void *node) { return loia::format("n{:x}", reinterpret_cast<loia::uptr>(node)); }

loia::StrView basename(const char *path) noexcept {
    if (!path || path[0] == '\0') {
        return {};
    }
    loia::StrView sv(path);
    auto pos = sv.find_last_of(R"(/\)");
    return pos.has_value() ? sv.substr(*pos + 1) : sv;
}

void emit_async_node(const AsyncNode *node, loia::StrBuf &out) {
    auto file = basename(node->file);
    loia::String label;
    if (!file.empty()) {
        label = loia::format("{}\n{}\n{}:{}", label_of(node->kind), label_of(node->state), file, node->line);
    } else {
        label = loia::format("{}\n{}", label_of(node->kind), label_of(node->state));
    }

    loia::StrView shape = "box";
    loia::StrView color = "white";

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

    loia::format_to(out, "  {} [label=\"{}\", shape={}, style=filled, fillcolor={}];\n", node_id(node), label, shape, color);
}

void emit_sync_node(const SyncPrimitive *resource, loia::StrBuf &out) {
    auto file = basename(resource->file);
    loia::String label;
    if (!file.empty()) {
        label = loia::format("{}\n{}:{}", label_of(resource->kind), file, resource->line);
    } else {
        label = loia::String(label_of(resource->kind));
    }

    loia::format_to(out, "  {} [label=\"{}\", shape=ellipse, style=filled, fillcolor=\"{}\"];\n", node_id(resource), label, "#ADD8E6");
}

struct DotEmitter : AsyncVisitor<DotEmitter> {
    loia::StrBuf out;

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

    void visit_edge(const void *from, const void *to) { loia::format_to(out, "  {} -> {};\n", node_id(from), node_id(to)); }
};

} // namespace

loia::String dump_dot(const AsyncNode &root) {
    const auto *node = &root;
    while (auto *p = get_parent(*node)) {
        node = p;
    }

    DotEmitter emitter;
    emitter.out.append("digraph async_graph {\n");
    emitter.out.append("  rankdir=TB;\n");
    emitter.out.append("  node [fontname=\"Helvetica\", fontsize=10];\n");

    emitter.walk_node(*node);

    emitter.out.append("}\n");
    return emitter.out.take();
}

} // namespace lighter
