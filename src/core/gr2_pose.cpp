#include "gr2_pose.h"

// Curve evaluation is ported from blendergranny io_scene_gr2/gr2/animation.py, commit
// aec91bbd8e244d82277d1f5435dc20feff3086f9, under licenses/blendergranny-LICENSE.txt.

#include <algorithm>
#include <cmath>
#include <string_view>
#include <unordered_map>

namespace rerevved::tools
{
namespace
{

using Matrix = std::array<double, 16>;

double ratio(double numerator, double denominator)
{
    return std::abs(denominator) < 1e-12 ? 0.0 : numerator / denominator;
}

void normalize(std::span<double> values)
{
    double squares = 0.0;
    for (const double value : values)
    {
        squares += value * value;
    }
    if (squares > 0.0)
    {
        const auto scale = 1.0 / std::sqrt(squares);
        for (double& value : values)
        {
            value *= scale;
        }
    }
}

// Row major, for column vectors: the rotation times the scale and shear matrix, then the position.
Matrix localMatrix(const Gr2Transform& transform)
{
    const double                x = transform.orientation[0];
    const double                y = transform.orientation[1];
    const double                z = transform.orientation[2];
    const double                w = transform.orientation[3];
    const std::array<double, 9> rotation{
        1 - 2 * (y * y + z * z),
        2 * (x * y - z * w),
        2 * (x * z + y * w),
        2 * (x * y + z * w),
        1 - 2 * (x * x + z * z),
        2 * (y * z - x * w),
        2 * (x * z - y * w),
        2 * (y * z + x * w),
        1 - 2 * (x * x + y * y),
    };
    Matrix result{};
    for (std::size_t row = 0; row < 3; ++row)
    {
        for (std::size_t column = 0; column < 3; ++column)
        {
            for (std::size_t inner = 0; inner < 3; ++inner)
            {
                result[row * 4 + column] += rotation[row * 3 + inner] * transform.scaleShear[inner * 3 + column];
            }
        }
        result[row * 4 + 3] = transform.position[row];
    }
    result[15] = 1.0;
    return result;
}

Matrix multiply(const Matrix& left, const Matrix& right)
{
    Matrix result{};
    for (std::size_t row = 0; row < 4; ++row)
    {
        for (std::size_t column = 0; column < 4; ++column)
        {
            for (std::size_t inner = 0; inner < 4; ++inner)
            {
                result[row * 4 + column] += left[row * 4 + inner] * right[inner * 4 + column];
            }
        }
    }
    return result;
}

} // namespace

std::expected<void, Gr2Error> EvaluateGr2Curve(const Gr2Curve& curve, float time, float timeStep, std::span<float> values)
{
    const std::size_t dimension = curve.dimension;
    if (dimension == 0 || values.size() != dimension || curve.controls.size() % dimension != 0 || !std::isfinite(time))
    {
        return std::unexpected(Gr2Error::InvalidCurve);
    }
    const auto rows = curve.controls.size() / dimension;
    if (rows == 0)
    {
        for (std::size_t index = 0; index < dimension; ++index)
        {
            const bool one = dimension == 9 ? index % 4 == 0 : dimension == 4 && index == 3;
            values[index]  = one ? 1.0F : 0.0F;
        }
        return {};
    }
    const auto row = [&](std::size_t index)
    {
        return curve.controls.begin() + static_cast<std::ptrdiff_t>(std::min(index, rows - 1) * dimension);
    };

    std::array<double, 3>      weights{ 1.0, 0.0, 0.0 };
    std::array<std::size_t, 3> sources{};
    std::size_t                used  = 1;
    const auto&                knots = curve.knots;
    if (knots.empty())
    {
        const double position = rows > 1 && timeStep > 0.0F ? std::clamp(double(time) / timeStep, 0.0, double(rows - 1)) : 0.0;
        const auto   first    = static_cast<std::size_t>(position);
        sources               = { first, first + 1, 0 };
        weights               = { 1.0 - (position - double(first)), position - double(first), 0.0 };
        used                  = 2;
    }
    else
    {
        if (knots.size() != rows)
        {
            return std::unexpected(Gr2Error::InvalidCurve);
        }
        if (curve.degree > 2)
        {
            return std::unexpected(Gr2Error::UnsupportedCurve);
        }
        const auto found  = static_cast<std::size_t>(std::ranges::find_if(knots, [&](float knot)
                                                                          {
                                                                             return knot > time;
                                                                          }) -
                                                     knots.begin());
        const auto center = std::min(found, rows - 1);
        const auto knot   = [&](std::size_t back)
        {
            return double(knots[center >= back ? center - back : 0]);
        };
        if (curve.degree == 0 || rows == 1)
        {
            sources = { center, 0, 0 };
        }
        else if (curve.degree == 1)
        {
            const auto blend = ratio(time - knot(1), knot(0) - knot(1));
            sources          = { center >= 1 ? center - 1 : 0, center, 0 };
            weights          = { 1.0 - blend, blend, 0.0 };
            used             = 2;
        }
        else
        {
            const auto next    = double(knots[std::min(center + 1, rows - 1)]);
            const auto l0      = ratio(time - knot(1), knot(0) - knot(1));
            const auto l1First = ratio(time - knot(2), knot(0) - knot(2));
            const auto l1Next  = ratio(time - knot(1), next - knot(1));
            const auto lower   = (l1First + l0) - l0 * l1First;
            sources            = { center >= 2 ? center - 2 : 0, center >= 1 ? center - 1 : 0, center };
            weights            = { 1.0 - lower, lower - l0 * l1Next, l0 * l1Next };
            used               = 3;
        }
    }

    std::array<double, 9> small{};
    std::vector<double>   large;
    std::span<double>     result = small;
    if (dimension > small.size())
    {
        large.resize(dimension);
        result = large;
    }
    result = result.first(dimension);
    // A quaternion and its negation are one rotation, so each row takes the sign that keeps it within a quarter turn of the row before.
    std::array<double, 4> previous{};
    for (std::size_t source = 0; source < used; ++source)
    {
        const auto from = row(sources[source]);
        double     sign = 1.0;
        if (dimension == 4 && source > 0)
        {
            double along = 0.0;
            for (std::size_t index = 0; index < 4; ++index)
            {
                along += previous[index] * double(from[static_cast<std::ptrdiff_t>(index)]);
            }
            sign = along < 0.0 ? -1.0 : 1.0;
        }
        for (std::size_t index = 0; index < dimension; ++index)
        {
            const auto value = sign * double(from[static_cast<std::ptrdiff_t>(index)]);
            result[index] += weights[source] * value;
            if (index < previous.size())
            {
                previous[index] = value;
            }
        }
    }
    if (dimension == 4 && used > 1)
    {
        normalize(result);
    }
    for (std::size_t index = 0; index < dimension; ++index)
    {
        values[index] = static_cast<float>(result[index]);
        if (!std::isfinite(values[index]))
        {
            return std::unexpected(Gr2Error::NonFiniteValue);
        }
    }
    return {};
}

std::expected<Gr2Transform, Gr2Error> SampleGr2Track(const Gr2TransformTrack& track, float time, float timeStep)
{
    Gr2Transform transform;
    for (const auto& result : { EvaluateGr2Curve(track.position, time, timeStep, transform.position), EvaluateGr2Curve(track.orientation, time, timeStep, transform.orientation), EvaluateGr2Curve(track.scaleShear, time, timeStep, transform.scaleShear) })
    {
        if (!result)
        {
            return std::unexpected(result.error());
        }
    }
    return transform;
}

std::expected<std::vector<std::array<float, 16>>, Gr2Error> Gr2WorldTransforms(const Gr2Skeleton& skeleton, std::span<const Gr2Transform> locals)
{
    const auto count = skeleton.bones.size();
    if (locals.size() != count)
    {
        return std::unexpected(Gr2Error::InvalidSkeleton);
    }
    std::vector<Matrix>       world(count);
    std::vector<std::uint8_t> done(count, 0);
    for (std::size_t resolved = 0; resolved < count;)
    {
        const auto before = resolved;
        for (std::size_t index = 0; index < count; ++index)
        {
            const auto parent = skeleton.bones[index].parentIndex;
            if (done[index] != 0 || parent < -1 || parent >= static_cast<std::int64_t>(count))
            {
                continue;
            }
            if (parent != -1 && done[static_cast<std::size_t>(parent)] == 0)
            {
                continue;
            }
            const auto local = localMatrix(locals[index]);
            world[index]     = parent == -1 ? local : multiply(world[static_cast<std::size_t>(parent)], local);
            done[index]      = 1;
            ++resolved;
        }
        if (resolved == before)
        {
            return std::unexpected(Gr2Error::InvalidSkeleton);
        }
    }
    std::vector<std::array<float, 16>> result(count);
    for (std::size_t index = 0; index < count; ++index)
    {
        for (std::size_t cell = 0; cell < 16; ++cell)
        {
            // Stored matrices keep the translation in the last row, so transpose.
            result[index][cell] = static_cast<float>(world[index][(cell % 4) * 4 + cell / 4]);
            if (!std::isfinite(result[index][cell]))
            {
                return std::unexpected(Gr2Error::NonFiniteValue);
            }
        }
    }
    return result;
}

std::expected<Gr2Pose, Gr2Error> PoseGr2Skeleton(const Gr2Skeleton& skeleton, const Gr2TrackGroup* tracks, float time, float timeStep)
{
    std::unordered_map<std::string_view, const Gr2TransformTrack*> byName;
    if (tracks != nullptr)
    {
        for (const auto& track : tracks->transformTracks)
        {
            byName.emplace(track.name, &track);
        }
    }
    Gr2Pose                   pose;
    std::vector<Gr2Transform> locals;
    for (const auto& bone : skeleton.bones)
    {
        const auto found = byName.find(bone.name);
        pose.tracked.push_back(found != byName.end() ? 1 : 0);
        if (found == byName.end())
        {
            locals.push_back(bone.transform);
            continue;
        }
        const auto sampled = SampleGr2Track(*found->second, time, timeStep);
        if (!sampled)
        {
            return std::unexpected(sampled.error());
        }
        locals.push_back(*sampled);
    }
    auto world = Gr2WorldTransforms(skeleton, locals);
    if (!world)
    {
        return std::unexpected(world.error());
    }
    pose.world = std::move(*world);
    return pose;
}

std::expected<std::vector<std::array<float, 3>>, Gr2Error> SkinGr2Mesh(const Gr2Mesh& mesh, const Gr2Skeleton& skeleton, std::span<const std::array<float, 16>> world)
{
    if (world.size() != skeleton.bones.size() || (!mesh.boneWeights.empty() && (mesh.boneWeights.size() != mesh.positions.size() || mesh.boneIndices.size() != mesh.positions.size())))
    {
        return std::unexpected(Gr2Error::InvalidMesh);
    }
    // A position multiplies from the left as a row, in the stored cell order.
    std::vector<std::array<double, 16>> carriers;
    for (const auto& name : mesh.boneBindings)
    {
        const auto bone = std::ranges::find(skeleton.bones, name, &Gr2Bone::name);
        if (bone == skeleton.bones.end())
        {
            return std::unexpected(Gr2Error::InvalidMesh);
        }
        const auto&            posed = world[static_cast<std::size_t>(bone - skeleton.bones.begin())];
        std::array<double, 16> carrier{};
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t column = 0; column < 4; ++column)
            {
                for (std::size_t inner = 0; inner < 4; ++inner)
                {
                    carrier[row * 4 + column] += double(bone->inverseWorld[row * 4 + inner]) * double(posed[inner * 4 + column]);
                }
            }
        }
        carriers.push_back(carrier);
    }
    const auto carried = [](const std::array<double, 16>& carrier, const std::array<float, 3>& point, std::size_t axis)
    {
        return point[0] * carrier[axis] + point[1] * carrier[4 + axis] + point[2] * carrier[8 + axis] + carrier[12 + axis];
    };
    std::vector<std::array<float, 3>> result;
    result.reserve(mesh.positions.size());
    for (std::size_t index = 0; index < mesh.positions.size(); ++index)
    {
        const auto&           point = mesh.positions[index];
        std::array<double, 3> sum{};
        double                total = 0.0;
        if (mesh.boneWeights.empty())
        {
            if (!carriers.empty())
            {
                total = 1.0;
                for (std::size_t axis = 0; axis < 3; ++axis)
                {
                    sum[axis] = carried(carriers[0], point, axis);
                }
            }
        }
        else
        {
            for (std::size_t lane = 0; lane < 4; ++lane)
            {
                const double weight = mesh.boneWeights[index][lane];
                if (weight == 0.0)
                {
                    continue;
                }
                if (mesh.boneIndices[index][lane] >= carriers.size())
                {
                    return std::unexpected(Gr2Error::InvalidMesh);
                }
                total += weight;
                for (std::size_t axis = 0; axis < 3; ++axis)
                {
                    sum[axis] += weight * carried(carriers[mesh.boneIndices[index][lane]], point, axis);
                }
            }
        }
        std::array<float, 3> placed = point;
        if (total > 0.0)
        {
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                placed[axis] = static_cast<float>(sum[axis] / total);
            }
        }
        if (!std::isfinite(placed[0]) || !std::isfinite(placed[1]) || !std::isfinite(placed[2]))
        {
            return std::unexpected(Gr2Error::NonFiniteValue);
        }
        result.push_back(placed);
    }
    return result;
}

} // namespace rerevved::tools
