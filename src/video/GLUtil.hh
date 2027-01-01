// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef GLUTIL_HH
#define GLUTIL_HH

// Include GLEW headers.
#include <GL/glew.h>
// Include OpenGL headers.
#ifdef __APPLE__
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif

#include "MemBuffer.hh"
#include "gl_vec.hh"

#include <bit>
#include <cassert>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

// arbitrary but distinct values, (roughly) ordered according to version number
#define OPENGL_ES_2_0 1
#define OPENGL_2_1    2
#define OPENGL_3_3    3
#define OPENGL_VERSION OPENGL_2_1

namespace gl {

void checkGLError(std::string_view prefix);


// Dummy object, to be able to construct empty handler objects.
struct Null {};


/** OpenGL 2D texture with tracked dimensions. */
class Texture
{
public:
	Texture(const Texture&) = delete;
	Texture& operator=(const Texture&) = delete;

	/** Allocate an openGL texture name and set its sampling parameters. */
	explicit Texture(bool interpolation = false, bool wrap = false);
	/** Create null-handle (not yet allocate an openGL handle). */
	explicit Texture(Null) : textureId(0) {}
	/** Release openGL texture name. */
	~Texture() { reset(); }

	Texture(Texture&& other) noexcept
		: textureId(other.textureId)
		, textureSize(other.textureSize)
#ifndef NDEBUG
		, internalFormat(other.internalFormat)
#endif
	{
		other.textureId = 0; // 0 is not a valid openGL texture name
		other.textureSize = {0, 0};
#ifndef NDEBUG
		other.internalFormat = 0;
#endif
	}
	Texture& operator=(Texture&& other) noexcept {
		std::swap(textureId, other.textureId);
		std::swap(textureSize, other.textureSize);
#ifndef NDEBUG
		std::swap(internalFormat, other.internalFormat);
#endif
		return *this;
	}

	/** Allocate texture storage with undefined initial content. */
	Texture(ivec2 size, GLenum format = GL_RGBA);

	/** Allocate an openGL texture name. */
	void allocate();
	/** Release the openGL texture name and reset its cached size. */
	void reset();
	/** Returns the underlying openGL handler id.
	  * 0 iff no openGL texture is allocated.
	  */
	[[nodiscard]] GLuint get() const { return textureId; }
	/** Return as a 'void*' (needed for 'Dear ImGui'). */
	[[nodiscard]] unsigned long long getImGui() const {
		assert(textureId);
		return uintptr_t(textureId);
	}
	/** Make this texture active for subsequent texture operations. */
	void bind() const { glBindTexture(GL_TEXTURE_2D, textureId); }
	/** Enable/disable bilinear interpolation. */
	void setInterpolation(bool interpolation);
	void setWrapMode(bool wrap);

	void resize(ivec2 size, GLenum format = GL_RGBA);
	/** Upload a complete RGBA image, reusing storage when dimensions match. */
	void upload(ivec2 size, std::span<const uint32_t> pixels, bool wrap = false);
	/** Upload a complete image of unsigned-byte pixels in the given format. */
	void upload(ivec2 size, std::span<const uint8_t> pixels, GLenum format,
	            bool wrap = false);
	/** Update a rectangle in existing texture storage; this never allocates. */
	void uploadRect(ivec2 pos, ivec2 size, std::span<const uint32_t> pixels);
	void uploadRect(ivec2 pos, ivec2 size, std::span<const uint8_t> pixels,
	                GLenum format);

	[[nodiscard]] GLsizei getWidth () const { return textureSize.x; }
	[[nodiscard]] GLsizei getHeight() const { return textureSize.y; }
	[[nodiscard]] gl::ivec2 size() const { return textureSize; }

private:
	void checkFormat(GLenum format);
	void upload(ivec2 size, GLenum format, const void* pixels, bool wrap);
	void uploadRect(ivec2 pos, ivec2 size, GLenum format, const void* pixels);

	GLuint textureId;
	gl::ivec2 textureSize{0, 0};
#ifndef NDEBUG
	GLenum internalFormat = 0;
#endif

	friend class FrameBufferObject;
};

class FrameBufferObject
{
public:
	FrameBufferObject() = default;
	explicit FrameBufferObject(Texture& texture);
	FrameBufferObject(FrameBufferObject&& other) noexcept
		: bufferId(other.bufferId)
	{
		other.bufferId = 0;
	}
	FrameBufferObject& operator=(FrameBufferObject&& other) noexcept {
		std::swap(bufferId, other.bufferId);
		return *this;
	}
	~FrameBufferObject();

	void push();
	void pop();

private:
	GLuint bufferId = 0; // 0 is not a valid openGL name
	GLint previousId = 0;
};

/** Wrapper around a pixel buffer.
  * The pixel buffer will be allocated in VRAM if possible, in main RAM
  * otherwise.
  * The pixel type is templatized T.
  *
  * Note: openGL ES 2.0 does not yet support this. So for now we always use the
  * fallback implementation, maybe we can re-enable this when we switch to
  * openGL ES 3.0.
  */
template<typename T> class PixelBuffer
{
public:
	PixelBuffer();
	PixelBuffer(const PixelBuffer& other) = delete;
	PixelBuffer(PixelBuffer&& other) noexcept;
	PixelBuffer& operator=(const PixelBuffer& other) = delete;
	PixelBuffer& operator=(PixelBuffer&& other) noexcept;
	~PixelBuffer();

	/** Allocate the maximum required size for this buffer.
	  */
	void allocate(GLuint size);

	/** Bind this PixelBuffer. Must be called before the methods
	  * getOffset() or mapWrite() are used. (Is a wrapper around
	  * glBindBuffer).
	  */
	void bind() const;

	/** Unbind this buffer.
	  */
	void unbind() const;

	/** Maps the contents of this buffer into memory. The returned buffer
	  * is write-only (reading could be very slow or even result in a
	  * segfault).
	  * @return Pointer through which you can write pixels to this buffer,
	  *         or 0 if the buffer could not be mapped.
	  * @pre This PixelBuffer must be bound (see bind()) before calling
	  *      this method.
	  */
	[[nodiscard]] std::span<T> mapWrite();

	/** Unmaps the contents of this buffer.
	  * After this call, you must no longer use the pointer returned by
	  * mapWrite.
	  */
	void unmap() const;

private:
	/** Buffer for main RAM fallback (not allocated in the normal case).
	  */
	openmsx::MemBuffer<T> allocated;

	/** Handle of the GL buffer, or 0 if no GL buffer is available.
	  */
	//GLuint bufferId;
};

// class PixelBuffer

template<typename T>
PixelBuffer<T>::PixelBuffer() = default;
//{
//	glGenBuffers(1, &bufferId);
//}

template<typename T>
PixelBuffer<T>::~PixelBuffer() = default;
//{
//	glDeleteBuffers(1, &bufferId); // ok to delete '0'
//}

template<typename T>
PixelBuffer<T>::PixelBuffer(PixelBuffer<T>&& other) noexcept
	: allocated(std::move(other.allocated))
	//, bufferId(other.bufferId)
{
	//other.bufferId = 0;
}

template<typename T>
PixelBuffer<T>& PixelBuffer<T>::operator=(PixelBuffer<T>&& other) noexcept
{
	std::swap(allocated, other.allocated);
	//std::swap(bufferId,  other.bufferId);
	return *this;
}

template<typename T>
void PixelBuffer<T>::allocate(GLuint size)
{
	//if (bufferId != 0) {
	//	bind();
	//	// TODO make performance hint configurable?
	//	glBufferData(GL_PIXEL_UNPACK_BUFFER,
	//	             size * 4,
	//	             nullptr, // leave data undefined
	//	             GL_STREAM_DRAW); // performance hint
	//	unbind();
	//} else {
		allocated.resize(size);
	//}
}

template<typename T>
void PixelBuffer<T>::bind() const
{
	//if (bufferId != 0) {
	//	glBindBuffer(GL_PIXEL_UNPACK_BUFFER, bufferId);
	//}
}

template<typename T>
void PixelBuffer<T>::unbind() const
{
	//if (bufferId != 0) {
	//	glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
	//}
}

template<typename T>
std::span<T> PixelBuffer<T>::mapWrite()
{
	//if (bufferId != 0) {
	//	return std::bit_cast<T*>(glMapBuffer(
	//		GL_PIXEL_UNPACK_BUFFER, GL_WRITE_ONLY));
	//} else {
		return std::span{allocated};
	//}
}

template<typename T>
void PixelBuffer<T>::unmap() const
{
	//if (bufferId != 0) {
	//	glUnmapBuffer(GL_PIXEL_UNPACK_BUFFER);
	//}
}



/** Wrapper around an OpenGL shader: a program executed on the GPU.
  * This class is a base class for vertex and fragment shaders.
  */
class Shader
{
public:
	Shader(const Shader&) = delete;
	Shader(Shader&&) = delete;
	Shader& operator=(const Shader&) = delete;
	Shader& operator=(Shader&&) = delete;

protected:
	/** Instantiates a shader.
	  * @param type The shader type: GL_VERTEX_SHADER or GL_FRAGMENT_SHADER.
	  * @param filename The GLSL source code for the shader.
	  */
	Shader(GLenum type, std::string_view filename) {
		init(type, {}, filename);
	}
	Shader(GLenum type, std::string_view header, std::string_view filename) {
		init(type, header, filename);
	}
	~Shader();

private:
	void init(GLenum type, std::string_view header,
	                       std::string_view filename);

	friend class ShaderProgram;

private:
	GLuint handle;
};

/** Wrapper around an OpenGL vertex shader:
  * a program executed on the GPU that computes per-vertex stuff.
  */
class VertexShader : public Shader
{
public:
	/** Instantiates a vertex shader.
	  * @param filename The GLSL source code for the shader.
	  */
	explicit VertexShader(std::string_view filename)
		: Shader(GL_VERTEX_SHADER, filename) {}
	VertexShader(std::string_view header, std::string_view filename)
		: Shader(GL_VERTEX_SHADER, header, filename) {}
};

/** Wrapper around an OpenGL fragment shader:
  * a program executed on the GPU that computes the colors of pixels.
  */
class FragmentShader : public Shader
{
public:
	/** Instantiates a fragment shader.
	  * @param filename The GLSL source code for the shader.
	  */
	explicit FragmentShader(std::string_view filename)
		: Shader(GL_FRAGMENT_SHADER, filename) {}
	FragmentShader(std::string_view header, std::string_view filename)
		: Shader(GL_FRAGMENT_SHADER, header, filename) {}
};

/** Wrapper around an OpenGL program:
  * a collection of vertex and fragment shaders.
  */
class ShaderProgram
{
public:
	ShaderProgram(const ShaderProgram&) = delete;
	ShaderProgram(ShaderProgram&&) = delete;
	ShaderProgram& operator=(const ShaderProgram&) = delete;
	ShaderProgram& operator=(ShaderProgram&&) = delete;

	/** Create handler and allocate underlying openGL object. */
	ShaderProgram();

	/** Destroy handler object (release the underlying openGL object). */
	~ShaderProgram();

	/** Returns the underlying openGL handler id.
	  */
	[[nodiscard]] GLuint get() const { return handle; }

	/** Returns true iff this program was linked without errors.
	  * Note that this will certainly return false until link() is called.
	  */
	[[nodiscard]] bool isOK() const;

	/** Adds a given shader to this program.
	  */
	void attach(const Shader& shader);

	/** Links all attached shaders together into one program.
	  * This should be done before activating the program.
	  */
	void link();

	/** Bind the given name for a vertex shader attribute to the given
	  * location.
	  */
	void bindAttribLocation(unsigned index, const char* name);

	/** Gets a reference to a uniform variable declared in the shader source.
	  * Note that you have to activate this program before you can change
	  * the uniform variable's value.
	  */
	[[nodiscard]] GLint getUniformLocation(const char* name) const;

	/** Makes this program the active shader program.
	  * This requires that the program is already linked.
	  */
	void activate() const;

	void validate() const;

private:
	GLuint handle;
};

class BufferObject
{
public:
	BufferObject();
	BufferObject(const BufferObject&) = delete;
	BufferObject& operator=(const BufferObject&) = delete;
	~BufferObject();

	BufferObject(BufferObject&& other) noexcept
		: bufferId(other.bufferId)
	{
		other.bufferId = 0;
	}
	BufferObject& operator=(BufferObject&& other) noexcept {
		std::swap(bufferId, other.bufferId);
		return *this;
	}

	[[nodiscard]] GLuint get() const { return bufferId; }

private:
	GLuint bufferId;
};

} // namespace gl

#endif // GLUTIL_HH
