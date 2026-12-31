#pragma once

#include <cmath>
#include <map>

#include "pita/pack.h"

namespace rerun::view {

// The PS2 mesh has no shadow arrays. As at 0x11cd60, join corners at
// the same place in the same frame, across part and texture boundaries.
inline pita::MeshOutline shadowShape(const pita::Mesh& mesh) {
    constexpr uint16_t kCasts = 2;
    pita::MeshOutline out;
    using Point = std::pair<uint8_t, Vec3>;
    std::map<Point, uint16_t> points;
    const auto point = [&](uint16_t i) -> Point {
        const auto& v = mesh.vertices.at(i);
        for (float x : v.position)
            if (!std::isfinite(x)) throw FormatError("non-finite shadow corner");
        return {v.frame, v.position};
    };
    for (const auto& part : mesh.parts) {
        if (!(part.flags & kCasts)) continue;
        for (size_t i = part.triangleBegin; i < part.triangleEnd; ++i)
            for (uint16_t v : mesh.triangles.at(i).corner) points.try_emplace(point(v));
    }
    for (auto& [key, index] : points) {
        index = static_cast<uint16_t>(out.positions.size());
        out.positions.push_back(key.second);
        out.frameCounts.resize(key.first + 1u);
        ++out.frameCounts.back();
    }
    // One-based face numbers. Pair opposite directions only. An unpaired
    // edge is a rim, even when several sheets meet along the same line.
    std::multimap<std::pair<uint16_t, uint16_t>, size_t> open;
    const auto edge = [&](uint16_t a, uint16_t b) {
        const auto face = static_cast<uint16_t>(out.faces.size());
        const auto other = open.find({b, a});
        if (other == open.end()) {
            open.emplace(std::pair{a, b}, out.edges.size());
            out.edges.push_back({{a, b, face, 0}});
        } else {
            out.edges[other->second].index[3] = face;
            open.erase(other);
        }
    };
    for (const auto& part : mesh.parts) {
        if (!(part.flags & kCasts)) continue;
        for (size_t i = part.triangleBegin; i < part.triangleEnd; ++i) {
            const auto& corner = mesh.triangles.at(i).corner;
            const auto a = points.at(point(corner[0])), b = points.at(point(corner[1])), c = points.at(point(corner[2]));
            if (a == b || b == c || c == a) continue;  // strip connectors
            if (out.faces.size() == UINT16_MAX) throw FormatError("too many faces in shadow mesh");
            out.faces.push_back({{a, b, c, 0}});
            edge(a, b);
            edge(b, c);
            edge(c, a);
        }
    }
    return out;
}

}  // namespace rerun::view
