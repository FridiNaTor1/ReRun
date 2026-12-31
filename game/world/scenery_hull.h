#pragma once

#include <cmath>
#include <span>

#include "physics/body_data.h"
#include "pita/pack.h"

namespace rerun::world {

// A hull built from mesh corners has no disc object. Contact handlers
// still read its material, priority, type and flags at +0c through +0f.
// Define shared headers at namespace scope. A local static created
// during rollback setup would allocate its vectors in the first world.
class SceneryHull {
public:
    explicit SceneryHull(uint8_t priority, double radius = 0.125, uint8_t type = 0) : radius_(radius) {
        header_.values.push_back({{}, 0x0c, std::vector<uint8_t>{11, priority, type, physics::Shape::kManyPoints | physics::Shape::kSolid}});
    }

    physics::Shape make() const {
        physics::Shape piece;
        piece.source = &header_;
        piece.kind = physics::ShapeKind::Hull;
        piece.radius = radius_;
        piece.material = header_.byte(0x0c);
        piece.priority = header_.byte(0x0d);
        piece.type = header_.byte(0x0e);
        piece.flags = header_.byte(0x0f);
        return piece;
    }

    // Offsets on the 1/32 contact grid from the installed mesh.
    // Each convex piece gives a count followed by indices of corners.
    struct Corner { uint16_t vertex; int16_t x, y, z; };

    static physics::V3 point(const pita::Mesh& mesh, Corner c) {
        const auto& v = mesh.vertices.at(c.vertex).position;
        return physics::V3{std::round(v[0] * 32.0) + c.x, std::round(v[1] * 32.0) + c.y, std::round(v[2] * 32.0) + c.z} * 0.03125;
    }

    physics::Shape make(const pita::Mesh& mesh, std::span<const Corner> corners) const {
        auto piece = make();
        piece.points.reserve(corners.size());
        for (auto c : corners) piece.points.push_back(point(mesh, c));
        return piece;
    }

    void append(std::vector<physics::Shape>& shapes, const pita::Mesh& mesh, std::span<const Corner> corners,
                std::span<const uint8_t> pieces, physics::V3 origin = {}) const { cut(shapes, mesh, corners, pieces, origin); }
    // For more than 255 corners
    void append(std::vector<physics::Shape>& shapes, const pita::Mesh& mesh, std::span<const Corner> corners,
                std::span<const uint16_t> pieces, physics::V3 origin = {}) const { cut(shapes, mesh, corners, pieces, origin); }

private:
    template <typename Index>
    void cut(std::vector<physics::Shape>& shapes, const pita::Mesh& mesh, std::span<const Corner> corners,
                std::span<const Index> pieces, physics::V3 origin) const {
        std::vector<physics::V3> points;
        points.reserve(corners.size());
        for (auto c : corners) points.push_back(point(mesh, c) - origin);
        while (!pieces.empty()) {
            auto& piece = shapes.emplace_back(make());
            for (auto i : pieces.subspan(1, pieces.front())) piece.points.push_back(points.at(i));
            pieces = pieces.subspan(pieces.front() + 1);
        }
    }

    physics::f32 radius_;
    pita::Object header_;
};

}  // namespace rerun::world
