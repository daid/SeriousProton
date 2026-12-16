#include "graphics/texture.h"
#include "graphics/opengl.h"

#include <SDL_assert.h>

#include <algorithm>

namespace {

bool isPowerOfTwo(uint32_t value)
{
	return value != 0 && (value & (value - 1)) == 0;
}

}

namespace sp {

Texture::Texture() = default;
Texture::~Texture() = default;

void BasicTexture::setRepeatedBindless(bool repeated)
{
	SDL_assert(handle != 0);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, repeated ? GL_REPEAT : GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, repeated ? GL_REPEAT : GL_CLAMP_TO_EDGE);
}

void BasicTexture::setRepeated(bool repeated)
{
	glBindTexture(GL_TEXTURE_2D, handle);
	setRepeatedBindless(repeated);
	glBindTexture(GL_TEXTURE_2D, GL_NONE);
}

void BasicTexture::setSmoothBindless(bool smooth)
{
	SDL_assert(handle != 0);
	smooth_filtering = smooth;
	// Magnification has no level to pick from, so it never takes a mipmap enum.
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, smooth ? GL_LINEAR : GL_NEAREST);
	GLint min_filter = smooth ? GL_LINEAR : GL_NEAREST;
	if (mip_count > 1)
	{
		switch (mipmap_filter)
		{
		case MipmapFilter::None:
			break;
		case MipmapFilter::Nearest:
			min_filter = smooth ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST;
			break;
		case MipmapFilter::Linear:
			min_filter = smooth ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR;
			break;
		}
	}
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, min_filter);
}

void BasicTexture::setSmooth(bool smooth)
{
	SDL_assert(handle != 0);
	glBindTexture(GL_TEXTURE_2D, handle);
	setSmoothBindless(smooth);
	glBindTexture(GL_TEXTURE_2D, GL_NONE);
}

bool BasicTexture::generateMipmaps()
{
	SDL_assert(handle != 0);
	if (mip_count > 1)
		return true;
	// The bundled glad loads glGenerateMipmap only from GLES2 or
	// GL_ARB_framebuffer_object, so desktop contexts may lack it.
	if (!glad_glGenerateMipmap)
		return false;
	if (compressed)
		return false;
	if (!isPowerOfTwo(size.x) || !isPowerOfTwo(size.y))
		return false;

	// glGenerateMipmap derives its level count from the level 0 upload, so this
	// loop must match GL exactly or the min filter references levels that do not exist.
	uint32_t largest = std::max(size.x, size.y);
	uint32_t levels = 1;
	while (largest > 1)
	{
		largest >>= 1;
		levels++;
	}

	glBindTexture(GL_TEXTURE_2D, handle);
	glGenerateMipmap(GL_TEXTURE_2D);
	mip_count = levels;
	// Re-apply the filter, the min filter has to reference the new levels.
	setSmoothBindless(smooth_filtering);
	glBindTexture(GL_TEXTURE_2D, GL_NONE);
	return true;
}

void BasicTexture::setMipmapFilter(MipmapFilter filter)
{
	SDL_assert(handle != 0);
	mipmap_filter = filter;
	glBindTexture(GL_TEXTURE_2D, handle);
	setSmoothBindless(smooth_filtering);
	glBindTexture(GL_TEXTURE_2D, GL_NONE);
}

void BasicTexture::setAnisotropy(float anisotropy)
{
	SDL_assert(handle != 0);
	if (gl::maxTextureAnisotropy <= 1.0f)
		return;
	glBindTexture(GL_TEXTURE_2D, handle);
	glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::clamp(anisotropy, 1.0f, gl::maxTextureAnisotropy));
	glBindTexture(GL_TEXTURE_2D, GL_NONE);
}

void BasicTexture::uploadLevel(int32_t level, const glm::uvec2& size, uint32_t native_format, const void* pixels, size_t byte_count)
{
	if (native_format == GL_RGBA)
		glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA, size.x, size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	else
		glCompressedTexImage2D(GL_TEXTURE_2D, level, native_format, static_cast<GLsizei>(size.x), static_cast<GLsizei>(size.y), 0, static_cast<GLsizei>(byte_count), pixels);
}

BasicTexture::BasicTexture(const glm::uvec2& size, uint32_t native_format, const void* pixels, size_t byte_count)
	:compressed{native_format != GL_RGBA}, size{size}
{
	glGenTextures(1, &handle);
	glBindTexture(GL_TEXTURE_2D, handle);
	uploadLevel(0, size, native_format, pixels, byte_count);

	setRepeatedBindless(false);
	setSmoothBindless(false);
	glBindTexture(GL_TEXTURE_2D, GL_NONE);
}

BasicTexture::BasicTexture(const glm::uvec2& size, const std::vector<uint8_t>& pixels, uint32_t native_format)
	:BasicTexture(size, native_format, pixels.data(), pixels.size())
{
}

BasicTexture::BasicTexture(const std::vector<TextureMipLevel>& mip_levels, uint32_t native_format)
	:mip_count{static_cast<uint32_t>(mip_levels.size())}, compressed{native_format != GL_RGBA}, size{mip_levels.empty() ? glm::uvec2{0, 0} : mip_levels.front().size}
{
	SDL_assert(!mip_levels.empty());
	if (mip_levels.empty())
		return;

	// A chain that does not reach 1x1 leaves the texture incomplete under GLES2,
	// which samples as black. Fall back to filtering off the base level only.
	const auto& smallest = mip_levels.back().size;
	if (smallest.x != 1 || smallest.y != 1)
		mip_count = 1;

	glGenTextures(1, &handle);
	glBindTexture(GL_TEXTURE_2D, handle);
	for (uint32_t level = 0; level < mip_count; level++)
		uploadLevel(static_cast<int32_t>(level), mip_levels[level].size, native_format, mip_levels[level].pixels.data(), mip_levels[level].pixels.size());

	setRepeatedBindless(false);
	setSmoothBindless(false);
	glBindTexture(GL_TEXTURE_2D, GL_NONE);
}


BasicTexture::BasicTexture(const Image& image)
	:BasicTexture(image.getSize(), GL_RGBA, image.getPtr(), 0)
{
}

BasicTexture::~BasicTexture()
{
	if (handle)
		glDeleteTextures(1, &handle);
}

BasicTexture::BasicTexture(BasicTexture&& other)
	:handle{other.handle}, mip_count{other.mip_count}, compressed{other.compressed}, smooth_filtering{other.smooth_filtering}, mipmap_filter{other.mipmap_filter}, size{other.size}
{
	other.handle = 0;
}

BasicTexture& BasicTexture::operator =(BasicTexture&& other)
{
	if (this != &other)
	{
		glDeleteTextures(1, &handle);
		handle = other.handle;
		mip_count = other.mip_count;
		compressed = other.compressed;
		smooth_filtering = other.smooth_filtering;
		mipmap_filter = other.mipmap_filter;
		size = other.size;
		other.handle = 0;
	}

	return *this;
}

void BasicTexture::bind()
{
    glBindTexture(GL_TEXTURE_2D, handle);
}
} // namespace sp
