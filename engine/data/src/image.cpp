#include "engine/data/image.hpp"

#include <stb_image.h>

#include <cstddef>
#include <format>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

#include "engine/core/file.hpp"
#include "engine/core/result.hpp"
#include "engine/core/types.hpp"

namespace engine::data {

core::Result<Image> decode_png(std::span<const u8> bytes, std::string_view source_name) {
    // stb_image measures the input with an int.
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return core::Error{std::format("{}: the file is too large", source_name)};
    }

    int width = 0;
    int height = 0;
    int channels_in_file = 0;
    // The last argument asks for 4 channels (RGBA) whatever the file holds, so
    // every Image has the same layout. stb_image allocates the pixels; we copy
    // them into a vector and free them with stbi_image_free.
    constexpr int RequestedChannels = 4;
    stbi_uc* pixels = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width,
                                            &height, &channels_in_file, RequestedChannels);
    if (pixels == nullptr) {
        // stbi_failure_reason: a short description of the last failure, such as
        // "bad png sig" (not a PNG file) or "unknown image type".
        return core::Error{
            std::format("{}: could not decode the image ({})", source_name, stbi_failure_reason()),
        };
    }

    const std::size_t size = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) *
                             static_cast<std::size_t>(RequestedChannels);
    Image image{
        .width = width,
        .height = height,
        .rgba_pixels = std::vector<u8>(pixels, pixels + size),
    };
    stbi_image_free(pixels);
    return image;
}

core::Result<Image> load_png_file(std::string_view utf8_path) {
    core::Result<std::vector<u8>> bytes = core::read_file(utf8_path);
    if (!bytes) {
        return bytes.error();
    }
    return decode_png(bytes.value(), utf8_path);
}

} // namespace engine::data
