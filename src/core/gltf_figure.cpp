#include "figure_model.h"

#include "figure_math.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>
#include <vector>

#include <cgltf.h>

namespace rerevved::tools
{
namespace
{

struct Refusal
{
    std::string message;
};

[[noreturn]] void refuse(std::string message)
{
    throw Refusal{ std::move(message) };
}

std::string labelOf(const cgltf_node* node)
{
    return node->name != nullptr && node->name[0] != '\0' ? std::format("'{}'", node->name) : "(unnamed)";
}

bool isConvention(std::string_view name)
{
    return name == kFigureRootBone || std::ranges::find(kFigureConventionBones, name) != kFigureConventionBones.end();
}

// Allows for the rounding of two float matrices that differ by one product. A component that is not finite differs.
bool sameMatrix(const figure::Matrix& a, const figure::Matrix& b)
{
    for (std::size_t index = 0; index < 16; ++index)
    {
        if (!std::isfinite(a[index]) || !std::isfinite(b[index]))
        {
            return false;
        }
        if (!(std::abs(a[index] - b[index]) <= 1e-3 + 1e-4 * std::max(std::abs(a[index]), std::abs(b[index]))))
        {
            return false;
        }
    }
    return true;
}

struct Primitive
{
    const cgltf_accessor* position = nullptr;
    const cgltf_accessor* normal   = nullptr;
    const cgltf_accessor* texcoord = nullptr;
    const cgltf_accessor* joints   = nullptr;
    const cgltf_accessor* weights  = nullptr;
    // Every weight set after the first. Each must hold only zeros.
    std::vector<const cgltf_accessor*> extraWeights;
};

// A float, or an unsigned byte or short that is normalized to 0 to 1.
bool isUnitScalar(const cgltf_accessor* accessor)
{
    return accessor->component_type == cgltf_component_type_r_32f || (accessor->normalized && (accessor->component_type == cgltf_component_type_r_8u || accessor->component_type == cgltf_component_type_r_16u));
}

void expectShape(const cgltf_accessor* accessor, cgltf_type type, std::string_view attribute, std::size_t primitive)
{
    if (accessor->type != type || accessor->is_sparse)
    {
        refuse(std::format("Primitive {} has a {} accessor of the wrong shape or with sparse data.", primitive, attribute));
    }
}

void expectComponents(bool valid, std::string_view attribute, std::size_t primitive)
{
    if (!valid)
    {
        refuse(std::format("Primitive {} has a {} accessor of an unsupported component type.", primitive, attribute));
    }
}

// Every accessor must hold its data inside its buffer view and the view inside its buffer. The sums are checked
// without overflow, before cgltf validates by multiplying the same numbers.
bool fits(std::uint64_t offset, std::uint64_t stride, std::uint64_t count, std::uint64_t element, std::uint64_t size)
{
    constexpr auto limit = std::numeric_limits<std::uint64_t>::max();
    if (count == 0)
    {
        return offset <= size;
    }
    if (stride != 0 && count - 1 > limit / stride)
    {
        return false;
    }
    auto span = stride * (count - 1);
    if (span > limit - element)
    {
        return false;
    }
    span += element;
    return offset <= limit - span && offset + span <= size;
}

void checkAccessors(const cgltf_data& data)
{
    for (cgltf_size index = 0; index < data.buffer_views_count; ++index)
    {
        const auto& view = data.buffer_views[index];
        if (view.buffer == nullptr || view.buffer->data == nullptr || view.offset > view.buffer->size || view.size > view.buffer->size - view.offset)
        {
            refuse(std::format("The buffer view {} lies outside its buffer.", index));
        }
    }
    for (cgltf_size index = 0; index < data.accessors_count; ++index)
    {
        const auto& accessor = data.accessors[index];
        if (accessor.is_sparse)
        {
            refuse(std::format("The accessor {} is sparse, which is not supported.", index));
        }
        if (accessor.buffer_view == nullptr)
        {
            refuse(std::format("The accessor {} has no buffer view, so it holds no data.", index));
        }
        if (accessor.component_type == cgltf_component_type_invalid || accessor.type == cgltf_type_invalid)
        {
            refuse(std::format("The accessor {} has an unknown type.", index));
        }
        const auto element = cgltf_calc_size(accessor.type, accessor.component_type);
        if (accessor.stride < element || !fits(accessor.offset, accessor.stride, accessor.count, element, accessor.buffer_view->size))
        {
            refuse(std::format("The accessor {} reaches outside its buffer view.", index));
        }
    }
}

Primitive findAttributes(const cgltf_primitive& primitive, std::size_t number)
{
    Primitive found;
    for (cgltf_size index = 0; index < primitive.attributes_count; ++index)
    {
        const auto& attribute = primitive.attributes[index];
        const auto* data      = attribute.data;
        if (attribute.type == cgltf_attribute_type_position && attribute.index == 0)
        {
            found.position = data;
        }
        else if (attribute.type == cgltf_attribute_type_normal && attribute.index == 0)
        {
            found.normal = data;
        }
        else if (attribute.type == cgltf_attribute_type_texcoord && attribute.index == 0)
        {
            found.texcoord = data;
        }
        else if (attribute.type == cgltf_attribute_type_joints && attribute.index == 0)
        {
            found.joints = data;
        }
        else if (attribute.type == cgltf_attribute_type_weights && attribute.index == 0)
        {
            found.weights = data;
        }
        else if (attribute.type == cgltf_attribute_type_weights)
        {
            found.extraWeights.push_back(data);
        }
    }
    const std::pair<const cgltf_accessor*, std::string_view> required[] = { { found.position, "POSITION" }, { found.normal, "NORMAL" }, { found.texcoord, "TEXCOORD_0" }, { found.joints, "JOINTS_0" }, { found.weights, "WEIGHTS_0" } };
    for (const auto& [accessor, name] : required)
    {
        if (accessor == nullptr)
        {
            refuse(std::format("Primitive {} has no {} attribute.", number, name));
        }
    }
    expectShape(found.position, cgltf_type_vec3, "POSITION", number);
    expectShape(found.normal, cgltf_type_vec3, "NORMAL", number);
    expectShape(found.texcoord, cgltf_type_vec2, "TEXCOORD_0", number);
    expectShape(found.joints, cgltf_type_vec4, "JOINTS_0", number);
    expectShape(found.weights, cgltf_type_vec4, "WEIGHTS_0", number);
    expectComponents(found.position->component_type == cgltf_component_type_r_32f, "POSITION", number);
    expectComponents(found.normal->component_type == cgltf_component_type_r_32f, "NORMAL", number);
    expectComponents(isUnitScalar(found.texcoord), "TEXCOORD_0", number);
    expectComponents((found.joints->component_type == cgltf_component_type_r_8u || found.joints->component_type == cgltf_component_type_r_16u) && !found.joints->normalized, "JOINTS_0", number);
    expectComponents(isUnitScalar(found.weights), "WEIGHTS_0", number);
    for (const auto* extra : found.extraWeights)
    {
        expectShape(extra, cgltf_type_vec4, "WEIGHTS_n", number);
        expectComponents(isUnitScalar(extra), "WEIGHTS_n", number);
    }
    if (found.position->count > kFigureMaximumVertices)
    {
        refuse(std::format("Primitive {} has more than {} vertices.", number, kFigureMaximumVertices));
    }
    std::vector<const cgltf_accessor*> same{ found.normal, found.texcoord, found.joints, found.weights };
    same.insert(same.end(), found.extraWeights.begin(), found.extraWeights.end());
    for (const auto* accessor : same)
    {
        if (accessor->count != found.position->count)
        {
            refuse(std::format("Primitive {} has attributes of different lengths.", number));
        }
    }
    return found;
}

using Quaternion = std::array<double, 4>;

figure::Matrix composeLocal(const std::array<double, 3>& translation, const Quaternion& rotation, const std::array<double, 3>& scale)
{
    const double   x = rotation[0], y = rotation[1], z = rotation[2], w = rotation[3];
    figure::Matrix m      = figure::Identity();
    figure::Cell(m, 0, 0) = (1 - 2 * (y * y + z * z)) * scale[0];
    figure::Cell(m, 1, 0) = 2 * (x * y + z * w) * scale[0];
    figure::Cell(m, 2, 0) = 2 * (x * z - y * w) * scale[0];
    figure::Cell(m, 0, 1) = 2 * (x * y - z * w) * scale[1];
    figure::Cell(m, 1, 1) = (1 - 2 * (x * x + z * z)) * scale[1];
    figure::Cell(m, 2, 1) = 2 * (y * z + x * w) * scale[1];
    figure::Cell(m, 0, 2) = 2 * (x * z + y * w) * scale[2];
    figure::Cell(m, 1, 2) = 2 * (y * z - x * w) * scale[2];
    figure::Cell(m, 2, 2) = (1 - 2 * (x * x + y * y)) * scale[2];
    for (int row = 0; row < 3; ++row)
    {
        figure::Cell(m, row, 3) = translation[static_cast<std::size_t>(row)];
    }
    return m;
}

Quaternion normalized(Quaternion q)
{
    const double length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (!(length > 1e-12))
    {
        return { 0, 0, 0, 1 };
    }
    for (auto& value : q)
    {
        value /= length;
    }
    return q;
}

Quaternion slerp(const Quaternion& a, Quaternion b, double alpha)
{
    double dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    if (dot < 0.0)
    {
        for (auto& value : b)
        {
            value = -value;
        }
        dot = -dot;
    }
    double weightA = 1.0 - alpha;
    double weightB = alpha;
    if (dot < 0.9995)
    {
        const double angle = std::acos(dot);
        const double sine  = std::sin(angle);
        weightA            = std::sin((1.0 - alpha) * angle) / sine;
        weightB            = std::sin(alpha * angle) / sine;
    }
    Quaternion result{};
    for (std::size_t index = 0; index < 4; ++index)
    {
        result[index] = weightA * a[index] + weightB * b[index];
    }
    return normalized(result);
}

// The keyframes of one channel. values holds the translation, rotation or scale numbers of each time in turn.
struct Channel
{
    std::vector<float> times;
    std::vector<float> values;
};

struct NodeChannels
{
    const Channel* translation = nullptr;
    const Channel* rotation    = nullptr;
    const Channel* scale       = nullptr;
};

bool isUnitComponent(const cgltf_accessor* accessor)
{
    return accessor->component_type == cgltf_component_type_r_32f || (accessor->normalized && (accessor->component_type == cgltf_component_type_r_8 || accessor->component_type == cgltf_component_type_r_8u || accessor->component_type == cgltf_component_type_r_16 || accessor->component_type == cgltf_component_type_r_16u));
}

Channel readChannel(const cgltf_animation_channel& source, std::string_view animation)
{
    const auto* sampler = source.sampler;
    if (sampler->interpolation != cgltf_interpolation_type_linear)
    {
        refuse(std::format("The animation '{}' uses {} interpolation, which is not supported. Bake it to LINEAR keyframes.", animation, sampler->interpolation == cgltf_interpolation_type_step ? "STEP" : "CUBICSPLINE"));
    }
    const auto* input  = sampler->input;
    const auto* output = sampler->output;
    const auto  width  = source.target_path == cgltf_animation_path_type_rotation ? std::size_t{ 4 } : std::size_t{ 3 };
    if (input->type != cgltf_type_scalar || input->component_type != cgltf_component_type_r_32f || input->count == 0 || input->count > kFigureMaximumSamples)
    {
        refuse(std::format("The animation '{}' has keyframe times that are not 1 to {} floats.", animation, kFigureMaximumSamples));
    }
    if (output->type != (width == 4 ? cgltf_type_vec4 : cgltf_type_vec3) || !(width == 4 ? isUnitComponent(output) : output->component_type == cgltf_component_type_r_32f) || output->count != input->count)
    {
        refuse(std::format("The animation '{}' has keyframe values of the wrong shape, type or count.", animation));
    }
    Channel channel;
    channel.times.resize(input->count);
    channel.values.resize(input->count * width);
    for (cgltf_size index = 0; index < input->count; ++index)
    {
        if (cgltf_accessor_read_float(input, index, &channel.times[index], 1) == 0 || cgltf_accessor_read_float(output, index, &channel.values[index * width], width) == 0)
        {
            refuse(std::format("The animation '{}' has a keyframe that could not be read.", animation));
        }
        if (!std::isfinite(channel.times[index]) || (index > 0 && !(channel.times[index] > channel.times[index - 1])))
        {
            refuse(std::format("The animation '{}' has keyframe times that are not finite and strictly increasing.", animation));
        }
    }
    if (!std::ranges::all_of(channel.values, [](float value)
                             {
                                 return std::isfinite(value);
                             }))
    {
        refuse(std::format("The animation '{}' has a keyframe value that is not a finite number.", animation));
    }
    return channel;
}

// The value holds before the first keyframe and after the last, and blends linearly between two.
template <std::size_t Width>
std::array<double, Width> evaluate(const Channel& channel, double time)
{
    const auto read = [&](std::size_t index)
    {
        std::array<double, Width> value{};
        for (std::size_t lane = 0; lane < Width; ++lane)
        {
            value[lane] = channel.values[index * Width + lane];
        }
        return value;
    };
    const auto after = static_cast<std::size_t>(std::ranges::upper_bound(channel.times, time) - channel.times.begin());
    if (after == 0)
    {
        return read(0);
    }
    if (after == channel.times.size())
    {
        return read(after - 1);
    }
    const double start = channel.times[after - 1];
    const double alpha = (time - start) / (static_cast<double>(channel.times[after]) - start);
    const auto   a     = read(after - 1);
    const auto   b     = read(after);
    if constexpr (Width == 4)
    {
        return slerp(a, b, alpha);
    }
    else
    {
        std::array<double, Width> value{};
        for (std::size_t lane = 0; lane < Width; ++lane)
        {
            value[lane] = a[lane] + (b[lane] - a[lane]) * alpha;
        }
        return value;
    }
}

Quaternion restRotation(const cgltf_node& node)
{
    return normalized({ node.rotation[0], node.rotation[1], node.rotation[2], node.rotation[3] });
}

std::vector<FigureAnimation> readAnimations(const cgltf_data& raw, const std::vector<const cgltf_node*>& boneNodes)
{
    std::vector<FigureAnimation> result;
    if (raw.animations_count > kFigureMaximumAnimations)
    {
        refuse(std::format("The model has more than {} animations.", kFigureMaximumAnimations));
    }
    const auto indexOf = [&](const cgltf_node* node)
    {
        return static_cast<std::size_t>(node - raw.nodes);
    };
    // The nodes the bones' world matrices pass through, listed with parents first.
    std::vector<bool> needed(raw.nodes_count, false);
    for (const auto* node : boneNodes)
    {
        for (const auto* above = node; above != nullptr; above = above->parent)
        {
            needed[indexOf(above)] = true;
        }
    }
    std::vector<const cgltf_node*> order;
    std::vector<const cgltf_node*> pending;
    for (cgltf_size index = raw.nodes_count; index > 0; --index)
    {
        if (raw.nodes[index - 1].parent == nullptr)
        {
            pending.push_back(&raw.nodes[index - 1]);
        }
    }
    while (!pending.empty())
    {
        const auto* node = pending.back();
        pending.pop_back();
        if (!needed[indexOf(node)])
        {
            continue;
        }
        order.push_back(node);
        for (cgltf_size child = node->children_count; child > 0; --child)
        {
            pending.push_back(node->children[child - 1]);
        }
    }
    std::vector<figure::Matrix> rest(raw.nodes_count);
    for (const auto* node : order)
    {
        auto& local = rest[indexOf(node)];
        if (node->has_matrix)
        {
            std::ranges::copy(node->matrix, local.begin());
        }
        else
        {
            local = composeLocal({ node->translation[0], node->translation[1], node->translation[2] }, restRotation(*node), { node->scale[0], node->scale[1], node->scale[2] });
        }
    }

    std::uint64_t matrices  = 0;
    std::uint64_t totalKeys = 0;
    for (cgltf_size number = 0; number < raw.animations_count; ++number)
    {
        const auto& animation = raw.animations[number];
        const auto  label     = animation.name != nullptr ? std::string(animation.name) : std::format("#{}", number);
        if (animation.channels_count == 0)
        {
            refuse(std::format("The animation '{}' has no channels.", label));
        }
        std::vector<Channel>      channels(animation.channels_count);
        std::vector<NodeChannels> byNode(raw.nodes_count);
        std::vector<double>       times;
        std::uint64_t             animationKeys = 0;
        for (cgltf_size index = 0; index < animation.channels_count; ++index)
        {
            const auto& source = animation.channels[index];
            if (source.target_path == cgltf_animation_path_type_weights)
            {
                refuse(std::format("The animation '{}' animates morph target weights, which are not supported.", label));
            }
            if (source.target_node == nullptr || source.sampler == nullptr || (source.target_path != cgltf_animation_path_type_translation && source.target_path != cgltf_animation_path_type_rotation && source.target_path != cgltf_animation_path_type_scale))
            {
                refuse(std::format("The animation '{}' has a channel that does not animate a node's translation, rotation or scale.", label));
            }
            if (source.target_node->has_matrix)
            {
                refuse(std::format("The animation '{}' animates the node {}, which has a matrix instead of translation, rotation and scale.", label, labelOf(source.target_node)));
            }
            const std::uint64_t keys = source.sampler->input->count;
            if (keys > kFigureMaximumAnimationKeys - animationKeys || keys > kFigureMaximumKeys - totalKeys)
            {
                refuse(std::format("The animation '{}' and the others hold more keyframes than the {} per animation or {} in all that this reader accepts.", label, kFigureMaximumAnimationKeys, kFigureMaximumKeys));
            }
            animationKeys += keys;
            totalKeys += keys;
            channels[index]     = readChannel(source, label);
            auto&        slot   = byNode[indexOf(source.target_node)];
            const auto*& target = source.target_path == cgltf_animation_path_type_translation ? slot.translation : source.target_path == cgltf_animation_path_type_rotation ? slot.rotation
                                                                                                                                                                            : slot.scale;
            if (target != nullptr)
            {
                refuse(std::format("The animation '{}' has two channels for one property of the node {}.", label, labelOf(source.target_node)));
            }
            target = &channels[index];
            times.insert(times.end(), channels[index].times.begin(), channels[index].times.end());
        }
        // Only exactly equal keyframe times are one sample.
        std::ranges::sort(times);
        std::vector<double> unique;
        for (const auto time : times)
        {
            if (unique.empty() || time != unique.back())
            {
                unique.push_back(time);
            }
        }
        if (unique.size() > kFigureMaximumSamples)
        {
            refuse(std::format("The animation '{}' has more than {} sample times.", label, kFigureMaximumSamples));
        }
        matrices += static_cast<std::uint64_t>(unique.size()) * boneNodes.size();
        if (matrices > kFigureMaximumAnimationMatrices)
        {
            refuse("The animations hold too many bone matrices.");
        }

        FigureAnimation item;
        item.name = animation.name != nullptr ? animation.name : "";
        std::vector<figure::Matrix> world(raw.nodes_count);
        for (const auto time : unique)
        {
            for (const auto* node : order)
            {
                const auto  at    = indexOf(node);
                const auto& slot  = byNode[at];
                auto        local = rest[at];
                if (slot.translation != nullptr || slot.rotation != nullptr || slot.scale != nullptr)
                {
                    std::array<double, 3> translation{ node->translation[0], node->translation[1], node->translation[2] };
                    std::array<double, 3> scale{ node->scale[0], node->scale[1], node->scale[2] };
                    auto                  rotation = restRotation(*node);
                    if (slot.translation != nullptr)
                    {
                        translation = evaluate<3>(*slot.translation, time);
                    }
                    if (slot.rotation != nullptr)
                    {
                        rotation = normalized(evaluate<4>(*slot.rotation, time));
                    }
                    if (slot.scale != nullptr)
                    {
                        scale = evaluate<3>(*slot.scale, time);
                    }
                    local = composeLocal(translation, rotation, scale);
                }
                world[at] = node->parent != nullptr ? figure::Multiply(world[indexOf(node->parent)], local) : local;
            }
            std::vector<std::array<float, 16>> sample(boneNodes.size());
            for (std::size_t bone = 0; bone < boneNodes.size(); ++bone)
            {
                const auto& source = world[indexOf(boneNodes[bone])];
                for (std::size_t cell = 0; cell < 16; ++cell)
                {
                    sample[bone][cell] = static_cast<float>(source[cell]);
                    if (!std::isfinite(sample[bone][cell]))
                    {
                        refuse(std::format("The animation '{}' moves the bone '{}' to a transform that is not a finite number.", label, boneNodes[bone]->name));
                    }
                }
            }
            item.times.push_back(static_cast<float>(time - unique.front()));
            item.worlds.push_back(std::move(sample));
        }
        result.push_back(std::move(item));
    }
    return result;
}

} // namespace

std::expected<FigureInput, std::string> ReadGltfFigure(std::span<const std::byte> glb)
try
{
    if (glb.size() < 12 || std::memcmp(glb.data(), "glTF", 4) != 0)
    {
        refuse("The file is not a glTF binary (.glb).");
    }
    cgltf_options options{};
    cgltf_data*   raw = nullptr;
    if (cgltf_parse(&options, glb.data(), glb.size(), &raw) != cgltf_result_success)
    {
        refuse("The glTF binary could not be read.");
    }
    const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(raw, cgltf_free);
    // No path is given, so a buffer in a separate file is refused rather than opened.
    if (cgltf_load_buffers(&options, raw, nullptr) != cgltf_result_success)
    {
        refuse("The glTF buffers could not be loaded. Buffers in separate files are not supported.");
    }
    checkAccessors(*raw);
    for (cgltf_size index = 0; index < raw->nodes_count; ++index)
    {
        const auto& node   = raw->nodes[index];
        const auto  finite = [](std::span<const cgltf_float> values)
        {
            return std::ranges::all_of(values, [](cgltf_float value)
                                       {
                                           return std::isfinite(value);
                                       });
        };
        if ((node.has_translation && !finite(node.translation)) || (node.has_rotation && !finite(node.rotation)) || (node.has_scale && !finite(node.scale)) || (node.has_matrix && !finite(node.matrix)))
        {
            refuse(std::format("The transform of the node {} is not a finite number.", labelOf(&node)));
        }
    }
    if (cgltf_validate(raw) != cgltf_result_success)
    {
        refuse("The file is not valid glTF 2.0.");
    }

    const cgltf_node* skinned = nullptr;
    for (cgltf_size index = 0; index < raw->nodes_count; ++index)
    {
        const auto* node = &raw->nodes[index];
        if (node->mesh == nullptr)
        {
            continue;
        }
        if (node->skin == nullptr)
        {
            refuse(std::format("The node {} holds a mesh without a skin. The figure must be one skinned mesh.", labelOf(node)));
        }
        if (skinned != nullptr)
        {
            refuse(std::format("The model holds more than one skinned mesh ({} and {}).", labelOf(skinned), labelOf(node)));
        }
        skinned = node;
    }
    if (skinned == nullptr)
    {
        refuse("The model has no skinned mesh. A figure needs a mesh with a skin.");
    }
    const auto* skin = skinned->skin;
    if (skin->joints_count == 0)
    {
        refuse("The skin has no joints.");
    }
    const auto indexOf = [&](const cgltf_node* node)
    {
        return static_cast<std::size_t>(node - raw->nodes);
    };
    std::vector<bool> isJoint(raw->nodes_count, false);
    for (cgltf_size joint = 0; joint < skin->joints_count; ++joint)
    {
        isJoint[indexOf(skin->joints[joint])] = true;
    }

    // The armature is everything under the skeleton root, plus every joint and every convention node.
    std::vector<const cgltf_node*> roots;
    if (skin->skeleton != nullptr)
    {
        roots.push_back(skin->skeleton);
    }
    else
    {
        for (cgltf_size joint = 0; joint < skin->joints_count; ++joint)
        {
            const auto* node = skin->joints[joint];
            bool        top  = true;
            for (const auto* above = node->parent; above != nullptr && top; above = above->parent)
            {
                top = !isJoint[indexOf(above)];
            }
            if (top && std::ranges::find(roots, node) == roots.end())
            {
                roots.push_back(node);
            }
        }
    }
    std::vector<bool>              included(raw->nodes_count, false);
    std::vector<const cgltf_node*> pending(roots.rbegin(), roots.rend());
    while (!pending.empty())
    {
        const auto* node = pending.back();
        pending.pop_back();
        if (node->mesh != nullptr && !isJoint[indexOf(node)])
        {
            continue;
        }
        included[indexOf(node)] = true;
        for (cgltf_size child = node->children_count; child > 0; --child)
        {
            pending.push_back(node->children[child - 1]);
        }
    }
    for (cgltf_size index = 0; index < raw->nodes_count; ++index)
    {
        const auto* node = &raw->nodes[index];
        if (isJoint[index] || (node->mesh == nullptr && node->name != nullptr && isConvention(node->name)))
        {
            included[index] = true;
        }
    }
    for (cgltf_size index = 0; index < raw->nodes_count; ++index)
    {
        const auto* node = &raw->nodes[index];
        if (!included[index] || node->name == nullptr || node->name != kFigureRootBone)
        {
            continue;
        }
        // Nothing above the root bone is part of the figure, and its transform stays in every world matrix.
        for (const auto* above = node->parent; above != nullptr; above = above->parent)
        {
            if (isJoint[indexOf(above)])
            {
                refuse(std::format("The skin joint {} is above {}, which must be the top of the armature.", labelOf(above), kFigureRootBone));
            }
            included[indexOf(above)] = false;
        }
    }

    FigureInput                                  figure;
    std::vector<const cgltf_node*>               boneNodes;
    std::vector<std::int32_t>                    boneOf(raw->nodes_count, -1);
    std::unordered_map<std::string, std::size_t> names;
    pending.clear();
    for (cgltf_size index = raw->nodes_count; index > 0; --index)
    {
        if (raw->nodes[index - 1].parent == nullptr)
        {
            pending.push_back(&raw->nodes[index - 1]);
        }
    }
    while (!pending.empty())
    {
        const auto* node = pending.back();
        pending.pop_back();
        for (cgltf_size child = node->children_count; child > 0; --child)
        {
            pending.push_back(node->children[child - 1]);
        }
        if (!included[indexOf(node)])
        {
            continue;
        }
        if (node->name == nullptr || node->name[0] == '\0')
        {
            refuse(std::format("Node {} of the armature has no name. Every bone needs one.", indexOf(node)));
        }
        if (!names.emplace(node->name, figure.bones.size()).second)
        {
            refuse(std::format("Two bones are named '{}'.", node->name));
        }
        FigureBone bone;
        bone.name = node->name;
        for (const auto* above = node->parent; above != nullptr; above = above->parent)
        {
            if (included[indexOf(above)])
            {
                bone.parent = boneOf[indexOf(above)];
                break;
            }
        }
        cgltf_node_transform_world(node, bone.world.data());
        for (const auto value : bone.world)
        {
            if (!std::isfinite(value))
            {
                refuse(std::format("The transform of the bone '{}' is not a finite number.", node->name));
            }
        }
        boneOf[indexOf(node)] = static_cast<std::int32_t>(figure.bones.size());
        boneNodes.push_back(node);
        figure.bones.push_back(std::move(bone));
    }

    std::vector<std::int32_t> jointBone(skin->joints_count);
    for (cgltf_size joint = 0; joint < skin->joints_count; ++joint)
    {
        const auto bone  = boneOf[indexOf(skin->joints[joint])];
        jointBone[joint] = bone;
        if (bone < 0)
        {
            refuse(std::format("The skin joint {} is not part of the armature.", labelOf(skin->joints[joint])));
        }
        auto& target = figure.bones[static_cast<std::size_t>(bone)];
        if (target.inverseBind)
        {
            continue;
        }
        std::array<float, 16> inverse{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        if (skin->inverse_bind_matrices != nullptr)
        {
            const auto* accessor = skin->inverse_bind_matrices;
            if (accessor->type != cgltf_type_mat4 || accessor->component_type != cgltf_component_type_r_32f || accessor->count < skin->joints_count || cgltf_accessor_read_float(accessor, joint, inverse.data(), 16) == 0)
            {
                refuse("The skin's inverse bind matrices are missing or too few.");
            }
        }
        // The glTF export of a posed armature keeps the rest pose in the matrices only, which this writer cannot follow.
        const auto expected = figure::InvertAffine(figure::Widen(target.world));
        if (!expected || !sameMatrix(*expected, figure::Widen(inverse)))
        {
            refuse(std::format("The inverse bind matrix of the bone '{}' does not match its transform, so the armature is posed or scaled unevenly. Export it in its rest pose.", target.name));
        }
        target.inverseBind = inverse;
    }

    figure.meshName = skinned->mesh->name != nullptr ? skinned->mesh->name : std::string();
    if (figure.meshName.empty())
    {
        figure.meshName = skinned->name != nullptr && skinned->name[0] != '\0' ? skinned->name : "mesh";
    }

    // Primitives that share all five vertex accessors share one vertex array.
    using Key = std::array<const cgltf_accessor*, 5>;
    std::map<Key, std::uint32_t>                 blocks;
    std::map<std::string, const cgltf_material*> materials;
    const auto*                                  mesh = skinned->mesh;
    std::set<const cgltf_accessor*>              checkedWeights;
    std::size_t                                  indexTotal = 0;
    if (mesh->primitives_count > kFigureMaximumGroups)
    {
        refuse(std::format("The mesh has more than {} primitives.", kFigureMaximumGroups));
    }
    for (cgltf_size number = 0; number < mesh->primitives_count; ++number)
    {
        const auto& primitive = mesh->primitives[number];
        if (primitive.type != cgltf_primitive_type_triangles)
        {
            refuse(std::format("Primitive {} is not a triangle list.", number));
        }
        if (primitive.has_draco_mesh_compression || primitive.targets_count != 0)
        {
            refuse(std::format("Primitive {} uses Draco compression or morph targets, which are not supported.", number));
        }
        const auto found = findAttributes(primitive, number);
        // A weight set after the first one is a fifth influence or more, which the writer cannot keep.
        for (const auto* extra : found.extraWeights)
        {
            if (!checkedWeights.insert(extra).second)
            {
                continue;
            }
            for (cgltf_size vertex = 0; vertex < extra->count; ++vertex)
            {
                std::array<float, 4> weights{};
                if (cgltf_accessor_read_float(extra, vertex, weights.data(), 4) == 0 || !std::ranges::all_of(weights, [](float weight)
                                                                                                             {
                                                                                                                 return weight == 0.0F;
                                                                                                             }))
                {
                    refuse(std::format("Vertex {} of primitive {} has more than 4 influences.", vertex, number));
                }
            }
        }
        if (primitive.material == nullptr || primitive.material->name == nullptr || primitive.material->name[0] == '\0')
        {
            refuse(std::format("Primitive {} has no named material.", number));
        }
        const auto sameName = materials.emplace(primitive.material->name, primitive.material).first;
        if (sameName->second != primitive.material)
        {
            refuse(std::format("Two materials are named '{}'.", primitive.material->name));
        }

        const Key key{ found.position, found.normal, found.texcoord, found.joints, found.weights };
        auto      block = blocks.find(key);
        if (block == blocks.end())
        {
            if (figure.vertices.size() + found.position->count > kFigureMaximumVertices)
            {
                refuse(std::format("The model has more than {} vertices.", kFigureMaximumVertices));
            }
            block = blocks.emplace(key, static_cast<std::uint32_t>(figure.vertices.size())).first;
            for (cgltf_size vertex = 0; vertex < found.position->count; ++vertex)
            {
                FigureVertex              item;
                std::array<cgltf_uint, 4> joints{};
                if (cgltf_accessor_read_float(found.position, vertex, item.position.data(), 3) == 0 || cgltf_accessor_read_float(found.normal, vertex, item.normal.data(), 3) == 0 ||
                    cgltf_accessor_read_float(found.texcoord, vertex, item.textureCoordinate.data(), 2) == 0 || cgltf_accessor_read_float(found.weights, vertex, item.weights.data(), 4) == 0 ||
                    cgltf_accessor_read_uint(found.joints, vertex, joints.data(), 4) == 0)
                {
                    refuse(std::format("Vertex {} of primitive {} could not be read.", vertex, number));
                }
                for (std::size_t lane = 0; lane < 4; ++lane)
                {
                    if (joints[lane] >= skin->joints_count)
                    {
                        refuse(std::format("Vertex {} of primitive {} names a joint the skin does not have.", vertex, number));
                    }
                    if (!std::isfinite(item.weights[lane]) || item.weights[lane] < 0.0F)
                    {
                        refuse(std::format("Vertex {} of primitive {} has a weight that is negative or not a finite number.", vertex, number));
                    }
                    item.joints[lane] = static_cast<std::uint32_t>(jointBone[joints[lane]]);
                }
                for (const auto value : { item.position[0], item.position[1], item.position[2], item.normal[0], item.normal[1], item.normal[2], item.textureCoordinate[0], item.textureCoordinate[1] })
                {
                    if (!std::isfinite(value))
                    {
                        refuse(std::format("Vertex {} of primitive {} has a value that is not a finite number.", vertex, number));
                    }
                }
                figure.vertices.push_back(item);
            }
        }

        if (primitive.indices != nullptr && (primitive.indices->type != cgltf_type_scalar || primitive.indices->is_sparse || !(primitive.indices->component_type == cgltf_component_type_r_8u || primitive.indices->component_type == cgltf_component_type_r_16u || primitive.indices->component_type == cgltf_component_type_r_32u)))
        {
            refuse(std::format("Primitive {} has an index accessor that is not unsigned integers.", number));
        }
        if ((primitive.indices != nullptr ? primitive.indices->count : found.position->count) > kFigureMaximumIndices - indexTotal)
        {
            refuse(std::format("The model has more than {} triangle corners.", kFigureMaximumIndices));
        }
        indexTotal += primitive.indices != nullptr ? primitive.indices->count : found.position->count;
        FigureGroup group;
        group.material   = primitive.material->name;
        const auto count = primitive.indices != nullptr ? primitive.indices->count : found.position->count;
        if (count == 0 || count % 3 != 0)
        {
            refuse(std::format("Primitive {} has no triangles or a partial one.", number));
        }
        for (cgltf_size corner = 0; corner < count; ++corner)
        {
            const auto vertex = primitive.indices != nullptr ? cgltf_accessor_read_index(primitive.indices, corner) : corner;
            if (vertex >= found.position->count)
            {
                refuse(std::format("Primitive {} has an index past its vertices.", number));
            }
            group.indices.push_back(block->second + static_cast<std::uint32_t>(vertex));
        }
        figure.groups.push_back(std::move(group));
    }
    if (figure.groups.empty())
    {
        refuse("The skinned mesh has no primitives.");
    }
    figure.animations = readAnimations(*raw, boneNodes);
    return figure;
}
catch (const Refusal& refusal)
{
    return std::unexpected(refusal.message);
}

} // namespace rerevved::tools
