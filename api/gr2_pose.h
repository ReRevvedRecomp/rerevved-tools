#pragma once

#include "gr2_document.h"

#include <array>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace rerevved::tools
{

// Writes curve.dimension values at a time in seconds. DaKeyframes32f rows sit one time step apart. Degrees 0, 1 and 2 work.
std::expected<void, Gr2Error> EvaluateGr2Curve(const Gr2Curve& curve, float time, float timeStep, std::span<float> values);

// flags is always 0.
std::expected<Gr2Transform, Gr2Error> SampleGr2Track(const Gr2TransformTrack& track, float time, float timeStep);

struct Gr2Pose
{
    // One matrix per bone in the cell order of Gr2Bone::inverseWorld, with the translation in cells 12 to 14.
    std::vector<std::array<float, 16>> world;
    std::vector<std::uint8_t>          tracked;
};

std::expected<std::vector<std::array<float, 16>>, Gr2Error> Gr2WorldTransforms(const Gr2Skeleton& skeleton, std::span<const Gr2Transform> locals);

std::expected<Gr2Pose, Gr2Error> PoseGr2Skeleton(const Gr2Skeleton& skeleton, const Gr2TrackGroup* tracks, float time, float timeStep);

std::expected<std::vector<std::array<float, 3>>, Gr2Error> SkinGr2Mesh(const Gr2Mesh& mesh, const Gr2Skeleton& skeleton, std::span<const std::array<float, 16>> world);

} // namespace rerevved::tools
