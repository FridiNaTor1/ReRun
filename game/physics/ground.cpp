#include "physics/ground.h"

#include <algorithm>

namespace rerun::physics {
namespace {

double middle(const Solid& s, size_t way) { return (s.extent.high[way] + s.extent.low[way]) * 0.5; }

void note(std::vector<int32_t>& changed, int32_t node) {
    if (std::find(changed.begin(), changed.end(), node) == changed.end()) changed.push_back(node);
}

Extent emptyExtent() {
    Extent e;
    e.low.fill(0.0), e.high.fill(0.0);
    return e;
}

double apart(const Extent& e, const V3& from) {
    const f32 x = (e.high[0] + e.low[0]) * 0.5 - from.x;
    const double y = (e.high[1] + e.low[1]) * 0.5 - from.y;
    const f32 mz = (e.high[2] + e.low[2]) * 0.5;
    const double z = mz - from.z;
    return x * x + (y * y + z * z);
}

}  // namespace

void Ground::split(size_t at, std::vector<Solid*>& solids, int depth) {
    Extent all = emptyExtent();
    if (!solids.empty()) all = solids.front()->extent;
    for (size_t i = 1; i < solids.size(); i++) all.grow(solids[i]->extent);
    nodes_[at].extent = all;
    if (depth >= 12 || solids.size() <= 4) {
        nodes_[at].child[0] = nodes_[at].child[1] = 0;
        nodes_[at].solids = solids;
        for (Solid* s : solids) s->leaf = static_cast<int32_t>(at);
        return;
    }
    // Along the way in which they reach the furthest, the first of equal ones
    size_t way = 0;
    f32 most = all.high[0] - all.low[0];
    for (size_t i = 1; i < Extent::kWays; i++)
        if (most < all.high[i] - all.low[i]) {
            most = all.high[i] - all.low[i];
            way = i;
        }
    const f32 cut = (all.high[way] + all.low[way]) * 0.5;
    std::vector<Solid*> halves[2];
    for (Solid* s : solids) halves[cut <= middle(*s, way)].push_back(s);
    if (halves[1].size() * 3 < halves[0].size() || halves[0].size() * 3 < halves[1].size()) {
        // Too uneven: half of them each, the greatest first
        halves[0].clear(), halves[1].clear();
        const size_t n = solids.size(), half = n / 2;
        for (size_t i = 0; i < half; i++) {
            size_t best = i;
            double greatest = middle(*solids[i], way);  // the first in a register, the others stored
            for (size_t k = i + 1; k < n; k++)
                if (greatest < middle(*solids[k], way)) {
                    greatest = f32(middle(*solids[k], way));
                    best = k;
                }
            std::swap(solids[i], solids[best]);
            halves[0].push_back(solids[i]);
        }
        halves[1].assign(solids.begin() + static_cast<std::ptrdiff_t>(half), solids.end());
    }
    for (int side = 0; side < 2; side++) {
        const size_t child = nodes_.size();
        nodes_.emplace_back();
        nodes_[child].parent = static_cast<int32_t>(at);
        nodes_[at].child[side] = static_cast<int32_t>(child);
        split(child, halves[side], depth + 1);
    }
}

void Ground::build() {
    std::vector<Solid*> all = std::move(nodes_.front().solids);
    nodes_.clear();
    nodes_.emplace_back();
    split(0, all, 0);
}

void Ground::measure(int32_t at) {
    for (; at >= 0; at = nodes_[static_cast<size_t>(at)].parent) {
        Node& node = nodes_[static_cast<size_t>(at)];
        if (node.child[0]) {
            node.extent = nodes_[static_cast<size_t>(node.child[0])].extent;
            node.extent.grow(nodes_[static_cast<size_t>(node.child[1])].extent);
            continue;
        }
        node.extent = node.solids.empty() ? emptyExtent() : node.solids.front()->extent;
        for (size_t i = 1; i < node.solids.size(); i++) node.extent.grow(node.solids[i]->extent);
    }
}

int32_t Ground::leafFor(const V3& centre) const {  // the child whose middle is nearer
    int32_t at = 0;
    while (nodes_[static_cast<size_t>(at)].child[0]) {
        const auto& child = nodes_[static_cast<size_t>(at)].child;
        const Extent &a = nodes_[static_cast<size_t>(child[0])].extent, &b = nodes_[static_cast<size_t>(child[1])].extent;
        at = apart(b, centre) <= apart(a, centre) ? child[1] : child[0];
    }
    return at;
}

void Ground::put(const std::vector<Solid*>& solids) {
    std::vector<int32_t> changed;
    for (Solid* s : solids) {
        const V3 centre{(s->extent.high[0] + s->extent.low[0]) * 0.5, (s->extent.high[1] + s->extent.low[1]) * 0.5, (s->extent.high[2] + s->extent.low[2]) * 0.5};
        if (s->leaf >= 0) {
            Node& now = nodes_[static_cast<size_t>(s->leaf)];
            if (s->extent.inside(now.extent)) continue;
            note(changed, s->leaf);
            if (now.extent.holds(centre)) continue;
            std::erase(now.solids, s);
        }
        const int32_t at = leafFor(centre);
        nodes_[static_cast<size_t>(at)].solids.push_back(s);
        s->leaf = at;
        note(changed, at);
    }
    for (const int32_t node : changed) measure(node);
}

void Ground::take(const std::vector<Solid*>& solids) {
    std::vector<int32_t> changed;
    for (Solid* s : solids) {
        if (s->leaf < 0) continue;
        std::erase(nodes_[static_cast<size_t>(s->leaf)].solids, s);
        note(changed, s->leaf);
        s->leaf = -1;
    }
    for (const int32_t node : changed) measure(node);
}

}  // namespace rerun::physics
