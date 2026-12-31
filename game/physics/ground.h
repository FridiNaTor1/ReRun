#pragma once
// The solids that never move, in a tree of two branches each (0x189080, 0x1cdb50, 0x1cd630). Its order decides in which order a body meets
// them, so it is built like the original's.
#include <vector>

#include "physics/solid.h"

namespace rerun::physics {

class Ground {
public:
    struct Node {  // 0x70 bytes
        Extent extent;
        int32_t child[2] = {0, 0};  // +60, +62; the original counts from the node on. 0: a leaf
        int32_t parent = -1;        // +64
        std::vector<Solid*> solids;  // +68, only in leaves
    };

    Ground() { nodes_.emplace_back(); }

    void build();                             // 0x189b60: once a level is complete. Before that all stand in the one leaf
    void put(const std::vector<Solid*>& solids);   // 0x1cdf80: new ones and moved ones into their leaves
    void take(const std::vector<Solid*>& solids);  // 0x1ce150

    // f(Solid&) for each one whose extent meets `extent`, in the tree's order (0x1b3210)
    template <typename F>
    void meeting(const Extent& extent, const F& f) const {
        walk(0, extent, f);
    }
    const std::vector<Node>& nodes() const { return nodes_; }
    std::vector<Node>& nodes() { return nodes_; }

private:
    template <typename F>
    void walk(size_t at, const Extent& extent, const F& f) const {
        for (;;) {
            const Node& node = nodes_[at];
            if (!node.child[0]) {
                for (size_t i = 0; i < node.solids.size(); i++)
                    if (extent.meets(node.solids[i]->extent)) f(*node.solids[i]);
                return;
            }
            const auto a = static_cast<size_t>(node.child[0]), b = static_cast<size_t>(node.child[1]);
            const bool first = nodes_[a].extent.meets(extent), second = nodes_[b].extent.meets(extent);
            if (!first && !second) return;
            if (first && second) walk(a, extent, f);
            at = second ? b : a;
        }
    }

    int32_t leafFor(const V3& centre) const;
    void split(size_t at, std::vector<Solid*>& solids, int depth);  // 0x189080
    void measure(int32_t at);                                       // 0x1cd630: of a node and all above it
    std::vector<Node> nodes_;
};

}  // namespace rerun::physics
