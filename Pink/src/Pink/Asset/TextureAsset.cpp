// TextureAsset.cpp — CPU decode + GPU upload split (Lesson 15).
//
// stb_image decodes from MEMORY (stbi_load_from_memory), which is what
// makes the split possible: the worker thread reads the file via the VFS
// and decodes it, and the main thread never touches the disk at all.
// This is also why the VFS's ReadFileBinary exists — the texture path
// never goes near stb's fopen.

#include "Pink/Asset/TextureAsset.h"
#include "Pink/Core/Log.h"
#include "Pink/Core/VirtualFileSystem.h"

#include <stb_image.h>

#include <sstream>
#include <string>

namespace Pink {
namespace {

// stb_image supports binary PNM (P5/P6), but not ASCII PNM (P2/P3).
// PinkMountain's checker.ppm is deliberately ASCII so it can live in Git
// as text, so decode that small format ourselves as a fallback.
bool DecodeAsciiPnm(const std::vector<uint8_t>& bytes,
                    uint32_t& outWidth, uint32_t& outHeight,
                    std::vector<uint8_t>& outPixels)
{
    std::string text(bytes.begin(), bytes.end());
    std::istringstream input(text);
    std::string magic;
    if (!(input >> magic) || (magic != "P2" && magic != "P3"))
        return false;

    auto nextInt = [&input](int& value) {
        std::string token;
        while (input >> token)
        {
            if (!token.empty() && token[0] == '#')
            {
                std::string restOfLine;
                std::getline(input, restOfLine);
                continue;
            }
            try
            {
                size_t used = 0;
                value = std::stoi(token, &used);
                return used == token.size();
            }
            catch (...)
            {
                return false;
            }
        }
        return false;
    };

    int width = 0, height = 0, maxValue = 0;
    if (!nextInt(width) || !nextInt(height) || !nextInt(maxValue) ||
        width <= 0 || height <= 0 || maxValue <= 0 || maxValue > 65535)
        return false;

    const int channels = magic == "P3" ? 3 : 1;
    std::vector<uint8_t> rgba(static_cast<size_t>(width) * height * 4);
    for (int y = 0; y < height; ++y)
    {
        // PNM rows are top-to-bottom; engine UVs expect bottom-to-top.
        const int flippedY = height - 1 - y;
        for (int x = 0; x < width; ++x)
        {
            int rgb[3] = { 0, 0, 0 };
            for (int c = 0; c < channels; ++c)
            {
                int value = 0;
                if (!nextInt(value) || value < 0 || value > maxValue)
                    return false;
                rgb[c] = (value * 255 + maxValue / 2) / maxValue;
            }
            if (channels == 1)
                rgb[1] = rgb[2] = rgb[0];

            const size_t offset =
                (static_cast<size_t>(flippedY) * width + x) * 4;
            rgba[offset + 0] = static_cast<uint8_t>(rgb[0]);
            rgba[offset + 1] = static_cast<uint8_t>(rgb[1]);
            rgba[offset + 2] = static_cast<uint8_t>(rgb[2]);
            rgba[offset + 3] = 255;
        }
    }

    outWidth = static_cast<uint32_t>(width);
    outHeight = static_cast<uint32_t>(height);
    outPixels = std::move(rgba);
    return true;
}

} // namespace

bool TextureAsset::DecodeFromFile(const std::string& logicalPath)
{
    std::vector<uint8_t> fileBytes;
    if (!VirtualFileSystem::ReadFileBinary(logicalPath, fileBytes))
        return false;

    // Force 4 channels: the GPU upload path (RGBA8) is then unconditional,
    // and SetData never has to guess the format from the channel count.
    int w = 0, h = 0, channels = 0;
    stbi_set_flip_vertically_on_load(true); // Lesson 10: UV origin is bottom-left
    unsigned char* pixels = stbi_load_from_memory(
        fileBytes.data(), static_cast<int>(fileBytes.size()), &w, &h, &channels, 4);
    if (!pixels)
    {
        if (DecodeAsciiPnm(fileBytes, m_Width, m_Height, m_Pixels))
            return true;
        PM_CORE_ERROR("TextureAsset: stb failed to decode '{}'", logicalPath);
        return false;
    }
    m_Width = static_cast<uint32_t>(w);
    m_Height = static_cast<uint32_t>(h);
    m_Pixels.assign(pixels, pixels + static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    stbi_image_free(pixels);
    return true;
}

bool TextureAsset::UploadToGPU()
{
    if (m_Pixels.empty() || m_Width == 0 || m_Height == 0)
        return false;
    m_Texture = Texture2D::Create(m_Width, m_Height);
    m_Texture->SetData(m_Pixels.data(), static_cast<uint32_t>(m_Pixels.size()));
    // Free the CPU copy: the GPU now owns the only copy. (If you later
    // need CPU pixels — e.g. for a lightmap baker — keep them and pay
    // the memory. For a game texture, drop them.)
    m_Pixels.clear();
    m_Pixels.shrink_to_fit();
    return true;
}

}
