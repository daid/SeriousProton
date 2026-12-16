#ifndef SP_GRAPHICS_TEXTURE_H
#define SP_GRAPHICS_TEXTURE_H

#include "nonCopyable.h"
#include "graphics/image.h"

#include <cstdint>
#include <vector>

namespace sp {

// How minification uses a texture's mip chain. None samples the base level
// only; Nearest picks one level (bilinear); Linear blends two (trilinear).
enum class MipmapFilter
{
    None,
    Nearest,
    Linear,
};

// A single level of a pre-built mipmap chain. Size is the logical (unpadded)
// size of the level; for block compressed formats pixels still holds whole
// blocks.
struct TextureMipLevel
{
    glm::uvec2 size;
    std::vector<uint8_t> pixels;
};

class Texture
{
public:
    Texture();
    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;
    virtual ~Texture();
    virtual void bind() = 0;
};

class BasicTexture final : public Texture
{
public:
    explicit BasicTexture(const Image& image);
    BasicTexture(const glm::uvec2& size, const std::vector<uint8_t>& pixels, uint32_t native_format);
    BasicTexture(const std::vector<TextureMipLevel>& mip_levels, uint32_t native_format);
    ~BasicTexture() override;
    BasicTexture(BasicTexture&&);
    BasicTexture& operator =(BasicTexture&&);

    void setRepeated(bool);
    void setSmooth(bool);

    // Fills levels 1..n from level 0. Only valid for uncompressed textures with
    // power-of-two dimensions: GLES2 leaves NPOT mipmaps undefined and cannot
    // generate levels for compressed formats. Also fails where the context
    // lacks glGenerateMipmap.
    bool generateMipmaps();
    bool hasMipmaps() const { return mip_count > 1; }
    // Takes effect only while the texture has a mip chain.
    void setMipmapFilter(MipmapFilter);
    // Clamped to [1, sp::gl::maxTextureAnisotropy]. No-op where anisotropic
    // filtering is unsupported.
    void setAnisotropy(float);

    virtual void bind() override;

    uint32_t getNativeHandle() const { return handle; }
private:
    BasicTexture(const glm::uvec2& size, uint32_t native_format, const void* pixels, size_t byte_count);
    static void uploadLevel(int32_t level, const glm::uvec2& size, uint32_t native_format, const void* pixels, size_t byte_count);
    void setSmoothBindless(bool);
    void setRepeatedBindless(bool);
    uint32_t handle = 0;
    // Either 1, or a complete chain down to 1x1. GLES2 has no GL_TEXTURE_MAX_LEVEL
    // to cap a partial chain with, and an incomplete texture samples as black.
    uint32_t mip_count = 1;
    bool compressed = false;
    bool smooth_filtering = false;
    MipmapFilter mipmap_filter = MipmapFilter::Nearest;
    glm::uvec2 size{0, 0};
};

}

#endif//SP_GRAPHICS_TEXTURE_H
