#include "StudioFeatures.h"

#include "StudioProject.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>
#include <utility>

namespace {

constexpr size_t MaxAnimations = 32;
constexpr size_t MaxAnimationTracks = 256;
constexpr size_t MaxKeyframes = 128;
constexpr size_t MaxGuiElements = 64;

bool ValidText(const std::string& value, size_t maxLength, bool allowEmpty)
{
    if (value.size() > maxLength || (!allowEmpty && value.empty()))
        return false;
    for (unsigned char character : value)
    {
        if ((character < 0x20 && character != '\t' && character != '\n' &&
             character != '\r') || character == 0x7f)
            return false;
    }
    return true;
}

bool ValidSingleLineText(const std::string& value, size_t maxLength,
                         bool allowEmpty)
{
    if (!ValidText(value, maxLength, allowEmpty))
        return false;
    for (unsigned char character : value)
        if (character < 0x20 || character == 0x7f)
            return false;
    return true;
}

bool ValidVector(const glm::vec3& value, float minimum, float maximum)
{
    return std::isfinite(value.x) && std::isfinite(value.y) &&
           std::isfinite(value.z) && value.x >= minimum && value.x <= maximum &&
           value.y >= minimum && value.y <= maximum &&
           value.z >= minimum && value.z <= maximum;
}

bool ReadVector(const nlohmann::json& data, const char* key,
                glm::vec3& result)
{
    const auto found = data.find(key);
    if (found == data.end() || !found->is_array() || found->size() != 3)
        return false;
    for (size_t i = 0; i < 3; ++i)
    {
        if (!(*found)[i].is_number())
            return false;
        const double value = (*found)[i].get<double>();
        if (!std::isfinite(value) ||
            value < static_cast<double>(std::numeric_limits<float>::lowest()) ||
            value > static_cast<double>(std::numeric_limits<float>::max()))
            return false;
        result[static_cast<glm::length_t>(i)] = static_cast<float>(value);
    }
    return true;
}

bool ReadString(const nlohmann::json& data, const char* key,
                std::string& value, bool required)
{
    const auto found = data.find(key);
    if (found == data.end())
        return !required;
    if (!found->is_string())
        return false;
    value = found->get<std::string>();
    return true;
}

bool ReadNumber(const nlohmann::json& data, const char* key, float& value,
                bool required)
{
    const auto found = data.find(key);
    if (found == data.end())
        return !required;
    if (!found->is_number())
        return false;
    const double number = found->get<double>();
    if (!std::isfinite(number) ||
        number < static_cast<double>(std::numeric_limits<float>::lowest()) ||
        number > static_cast<double>(std::numeric_limits<float>::max()))
        return false;
    value = static_cast<float>(number);
    return true;
}

bool PartExists(const std::vector<StudioPart>& parts, const std::string& name)
{
    return std::any_of(parts.begin(), parts.end(),
        [&](const StudioPart& part) { return part.name == name; });
}

bool ScriptDeclaresFunction(const std::string& script, const std::string& name)
{
    const std::vector<std::string> functions = StudioScriptFunctions(script);
    return std::find(functions.begin(), functions.end(), name) != functions.end();
}

bool ValidKeyframe(const StudioKeyframe& keyframe, float duration)
{
    return std::isfinite(keyframe.timeSeconds) &&
           keyframe.timeSeconds >= 0.0f && keyframe.timeSeconds <= duration &&
           ValidVector(keyframe.position, -10000.0f, 10000.0f) &&
           ValidVector(keyframe.rotation, -36000.0f, 36000.0f) &&
           ValidVector(keyframe.size, 0.05f, 1000.0f);
}

bool ParseKeyframe(const nlohmann::json& data, StudioKeyframe& keyframe)
{
    if (!data.is_object() || !data.contains("timeSeconds") ||
        !ReadNumber(data, "timeSeconds", keyframe.timeSeconds, true) ||
        !ReadVector(data, "position", keyframe.position) ||
        !ReadVector(data, "rotation", keyframe.rotation) ||
        !ReadVector(data, "size", keyframe.size))
        return false;
    return true;
}

nlohmann::json KeyframeToJson(const StudioKeyframe& keyframe)
{
    return {
        {"timeSeconds", keyframe.timeSeconds},
        {"position", {keyframe.position.x, keyframe.position.y,
                      keyframe.position.z}},
        {"rotation", {keyframe.rotation.x, keyframe.rotation.y,
                      keyframe.rotation.z}},
        {"size", {keyframe.size.x, keyframe.size.y, keyframe.size.z}},
    };
}

glm::vec3 Mix(const glm::vec3& from, const glm::vec3& to, float t)
{
    return from + (to - from) * t;
}

} // namespace

std::vector<std::string> StudioScriptFunctions(const std::string& script)
{
    auto validName = [](const std::string& name)
    {
        return !name.empty() && name.size() <= 48 &&
            std::all_of(name.begin(), name.end(), [](unsigned char ch)
            {
                return (ch >= 'a' && ch <= 'z') ||
                       (ch >= 'A' && ch <= 'Z') ||
                       (ch >= '0' && ch <= '9') || ch == '_';
            });
    };
    std::vector<std::string> names;
    size_t lineStart = 0;
    while (lineStart <= script.size())
    {
        const size_t lineEnd = script.find('\n', lineStart);
        const size_t end = lineEnd == std::string::npos ? script.size() : lineEnd;
        size_t position = lineStart;
        while (position < end &&
               (script[position] == ' ' || script[position] == '\t' ||
                script[position] == '\r'))
            ++position;
        if (position < end && script.compare(position, 2, "--") != 0)
        {
            while ((position = script.find("function", position)) != std::string::npos &&
                   position < end)
            {
                if (position > lineStart)
                {
                    const unsigned char previous =
                        static_cast<unsigned char>(script[position - 1]);
                    if ((previous >= 'a' && previous <= 'z') ||
                        (previous >= 'A' && previous <= 'Z') ||
                        (previous >= '0' && previous <= '9') || previous == '_')
                    {
                        position += 8;
                        continue;
                    }
                }
                size_t cursor = position + 8;
                while (cursor < end &&
                       (script[cursor] == ' ' || script[cursor] == '\t'))
                    ++cursor;
                if (cursor >= end || script[cursor++] != '(')
                {
                    position += 8;
                    continue;
                }
                while (cursor < end &&
                       (script[cursor] == ' ' || script[cursor] == '\t'))
                    ++cursor;
                if (cursor >= end || script[cursor++] != '"')
                {
                    position += 8;
                    continue;
                }
                const size_t nameEnd = script.find('"', cursor);
                if (nameEnd < end)
                {
                    const std::string name = script.substr(cursor, nameEnd - cursor);
                    cursor = nameEnd + 1;
                    while (cursor < end &&
                           (script[cursor] == ' ' || script[cursor] == '\t'))
                        ++cursor;
                    if (cursor < end && script[cursor] == ')' &&
                        validName(name) &&
                        std::find(names.begin(), names.end(), name) == names.end())
                        names.push_back(name);
                }
                position += 8;
            }
        }
        if (lineEnd == std::string::npos)
            break;
        lineStart = lineEnd + 1;
    }
    return names;
}

bool ValidateStudioFeatures(const std::vector<StudioAnimation>& animations,
                            const std::vector<StudioGuiElement>& guiElements,
                            const std::vector<StudioPart>& parts,
                            const std::string& script,
                            std::string& error)
{
    if (animations.size() > MaxAnimations || guiElements.size() > MaxGuiElements)
    {
        error = "Studio animation or GUI element limit exceeded";
        return false;
    }

    std::unordered_set<std::string> animationNames;
    for (const StudioAnimation& animation : animations)
    {
        if (!ValidSingleLineText(animation.name, 48, false) ||
            !std::isfinite(animation.durationSeconds) ||
            animation.durationSeconds < 0.1f ||
            animation.durationSeconds > 120.0f ||
            animation.tracks.empty() ||
            animation.tracks.size() > MaxAnimationTracks ||
            !animationNames.insert(animation.name).second)
        {
            error = "A Studio animation has invalid values or exceeds its limits";
            return false;
        }

        std::unordered_set<std::string> trackNames;
        for (const StudioAnimationTrack& track : animation.tracks)
        {
            if (!ValidSingleLineText(track.partName, 48, false) ||
                !PartExists(parts, track.partName) ||
                !trackNames.insert(track.partName).second ||
                track.keyframes.empty() || track.keyframes.size() > MaxKeyframes)
            {
                error = "An animation track has an invalid part or keyframe list";
                return false;
            }
            float previousTime = -1.0f;
            for (const StudioKeyframe& keyframe : track.keyframes)
            {
                if (!ValidKeyframe(keyframe, animation.durationSeconds) ||
                    keyframe.timeSeconds <= previousTime)
                {
                    error = "Animation keyframes must be finite and time-ordered";
                    return false;
                }
                previousTime = keyframe.timeSeconds;
            }
        }
    }

    std::unordered_set<std::string> elementIds;
    for (const StudioGuiElement& element : guiElements)
    {
        if (!ValidSingleLineText(element.id, 48, false) ||
            !elementIds.insert(element.id).second ||
            (element.type != "Frame" && element.type != "Text" &&
             element.type != "Button" && element.type != "Image") ||
            !std::isfinite(element.x) || !std::isfinite(element.y) ||
            !std::isfinite(element.width) || !std::isfinite(element.height) ||
            element.x < 0.0f || element.x > 1.0f ||
            element.y < 0.0f || element.y > 1.0f ||
            element.width < 0.02f || element.width > 1.0f ||
            element.height < 0.02f || element.height > 1.0f ||
            !ValidText(element.text, 256, true) ||
            !ValidSingleLineText(element.image, 80, true) ||
            (element.image != "Checker" && element.image != "Stripes" &&
             element.image != "Bricks" && element.image != "Tiles" &&
             element.image != "Wood") ||
            !ValidVector(element.color, 0.0f, 1.0f) ||
            (element.layout != "Absolute" && element.layout != "Center" &&
             element.layout != "StretchHorizontal" &&
             element.layout != "StretchVertical" && element.layout != "Stretch") ||
            !ValidSingleLineText(element.scriptFunction, 48, true) ||
            (!element.scriptFunction.empty() &&
             !ScriptDeclaresFunction(script, element.scriptFunction)))
        {
            error = "A Studio GUI element has invalid values";
            return false;
        }
    }
    return true;
}

bool ParseStudioAnimations(const nlohmann::json& data,
                           std::vector<StudioAnimation>& animations,
                           std::string& error)
{
    if (!data.is_array() || data.size() > MaxAnimations)
    {
        error = "Project animations must be a valid list of at most 32 clips";
        return false;
    }
    std::vector<StudioAnimation> parsed;
    for (const nlohmann::json& item : data)
    {
        if (!item.is_object() || !item.contains("tracks") ||
            !item["tracks"].is_array() ||
            item["tracks"].size() > MaxAnimationTracks)
        {
            error = "Project contains an invalid animation";
            return false;
        }
        StudioAnimation animation;
        if (!ReadString(item, "name", animation.name, true) ||
            !ReadNumber(item, "durationSeconds", animation.durationSeconds, true) ||
            !item.contains("loop") || !item["loop"].is_boolean())
        {
            error = "Project animation is missing a name, duration, or loop flag";
            return false;
        }
        animation.loop = item["loop"].get<bool>();
        for (const nlohmann::json& trackData : item["tracks"])
        {
            if (!trackData.is_object())
            {
                error = "Project animation contains an invalid track";
                return false;
            }
            StudioAnimationTrack track;
            if (!ReadString(trackData, "partName", track.partName, true) ||
                !trackData.contains("keyframes") ||
                !trackData["keyframes"].is_array() ||
                trackData["keyframes"].size() > MaxKeyframes)
            {
                error = "Project animation contains an invalid keyframe list";
                return false;
            }
            for (const nlohmann::json& frameData : trackData["keyframes"])
            {
                StudioKeyframe keyframe;
                if (!ParseKeyframe(frameData, keyframe))
                {
                    error = "Project animation contains an invalid keyframe";
                    return false;
                }
                track.keyframes.push_back(std::move(keyframe));
            }
            animation.tracks.push_back(std::move(track));
        }
        parsed.push_back(std::move(animation));
    }
    animations = std::move(parsed);
    return true;
}

bool ParseStudioGuiElements(const nlohmann::json& data,
                            std::vector<StudioGuiElement>& elements,
                            std::string& error)
{
    if (!data.is_array() || data.size() > MaxGuiElements)
    {
        error = "Project GUI elements must be a valid list of at most 64 items";
        return false;
    }
    std::vector<StudioGuiElement> parsed;
    for (const nlohmann::json& item : data)
    {
        if (!item.is_object())
        {
            error = "Project contains an invalid GUI element";
            return false;
        }
        StudioGuiElement element;
        if (!ReadString(item, "id", element.id, true) ||
            !ReadString(item, "type", element.type, false) ||
            !ReadNumber(item, "x", element.x, false) ||
            !ReadNumber(item, "y", element.y, false) ||
            !ReadNumber(item, "width", element.width, false) ||
            !ReadNumber(item, "height", element.height, false) ||
            !ReadString(item, "text", element.text, false) ||
            !ReadString(item, "image", element.image, false) ||
            !ReadString(item, "layout", element.layout, false) ||
            !ReadString(item, "scriptFunction", element.scriptFunction, false) ||
            !ReadVector(item, "color", element.color))
        {
            error = "Project GUI element contains an invalid field";
            return false;
        }
        parsed.push_back(std::move(element));
    }
    elements = std::move(parsed);
    return true;
}

nlohmann::json StudioAnimationsToJson(
    const std::vector<StudioAnimation>& animations)
{
    nlohmann::json result = nlohmann::json::array();
    for (const StudioAnimation& animation : animations)
    {
        nlohmann::json tracks = nlohmann::json::array();
        for (const StudioAnimationTrack& track : animation.tracks)
        {
            nlohmann::json keyframes = nlohmann::json::array();
            for (const StudioKeyframe& keyframe : track.keyframes)
                keyframes.push_back(KeyframeToJson(keyframe));
            tracks.push_back({
                {"partName", track.partName},
                {"keyframes", std::move(keyframes)},
            });
        }
        result.push_back({
            {"name", animation.name},
            {"durationSeconds", animation.durationSeconds},
            {"loop", animation.loop},
            {"tracks", std::move(tracks)},
        });
    }
    return result;
}

nlohmann::json StudioGuiElementsToJson(
    const std::vector<StudioGuiElement>& elements)
{
    nlohmann::json result = nlohmann::json::array();
    for (const StudioGuiElement& element : elements)
    {
        result.push_back({
            {"id", element.id},
            {"type", element.type},
            {"x", element.x},
            {"y", element.y},
            {"width", element.width},
            {"height", element.height},
            {"text", element.text},
            {"image", element.image},
            {"color", {element.color.x, element.color.y, element.color.z}},
            {"layout", element.layout},
            {"scriptFunction", element.scriptFunction},
        });
    }
    return result;
}

StudioKeyframe SampleStudioAnimation(const StudioAnimation& animation,
                                    const StudioAnimationTrack& track,
                                    float timeSeconds)
{
    if (track.keyframes.empty())
        return {};
    float time = std::clamp(timeSeconds, 0.0f, animation.durationSeconds);
    if (animation.loop && animation.durationSeconds > 0.0f)
        time = std::fmod(std::max(0.0f, timeSeconds), animation.durationSeconds);
    if (time <= track.keyframes.front().timeSeconds)
        return track.keyframes.front();
    if (time >= track.keyframes.back().timeSeconds)
        return track.keyframes.back();
    const auto next = std::upper_bound(track.keyframes.begin(), track.keyframes.end(), time,
        [](float value, const StudioKeyframe& keyframe)
        {
            return value < keyframe.timeSeconds;
        });
    const StudioKeyframe& to = *next;
    const StudioKeyframe& from = *(next - 1);
    const float span = to.timeSeconds - from.timeSeconds;
    const float amount = span > 0.0f ? (time - from.timeSeconds) / span : 0.0f;
    return {
        time,
        Mix(from.position, to.position, amount),
        Mix(from.rotation, to.rotation, amount),
        Mix(from.size, to.size, amount),
    };
}

StudioRect ResolveStudioGuiLayout(const StudioGuiElement& element,
                                  float screenWidth, float screenHeight)
{
    const float width = std::max(0.0f, screenWidth);
    const float height = std::max(0.0f, screenHeight);
    StudioRect result{
        element.x * width,
        element.y * height,
        element.width * width,
        element.height * height,
    };
    if (element.layout == "Center")
    {
        result.x = (width - result.width) * 0.5f;
        result.y = (height - result.height) * 0.5f;
    }
    else if (element.layout == "StretchHorizontal" ||
             element.layout == "Stretch")
    {
        result.width = std::max(0.0f, width - result.x * 2.0f);
    }
    if (element.layout == "StretchVertical" ||
        element.layout == "Stretch")
    {
        result.height = std::max(0.0f, height - result.y * 2.0f);
    }
    result.x = std::clamp(result.x, 0.0f, width);
    result.y = std::clamp(result.y, 0.0f, height);
    result.width = std::clamp(result.width, 0.0f, width - result.x);
    result.height = std::clamp(result.height, 0.0f, height - result.y);
    return result;
}
