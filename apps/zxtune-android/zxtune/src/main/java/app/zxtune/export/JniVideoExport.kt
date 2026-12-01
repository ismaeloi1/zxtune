/**
 * @file
 * @brief Native AV1/Opus encoder and containers writer (see src/media)
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.export

import java.nio.ByteBuffer

/**
 * Takes ownership of output descriptor. Not thread safe: single exporting thread is expected.
 */
class JniVideoExport(
    fd: Int,
    container: Container,
    val width: Int,
    val height: Int,
    fps: Int,
    videoParameters: String,
    audioBitrate: Int,
    title: String,
    author: String,
) : FrameSink {

    private var handle = create(fd, container.ordinal, width, height, fps, videoParameters, audioBitrate, title, author)

    /** Interleaved stereo samples at [SAMPLE_RATE] */
    override fun addAudio(samples: ShortArray, frames: Int) = addAudio(handle, samples, frames)

    /** RGBA picture of [width] x [height] in direct buffer */
    override fun addFrame(rgba: ByteBuffer, stride: Int) = addFrame(handle, rgba, stride)

    /** Encoded size so far */
    override val size
        get() = size(handle)

    /** @return final file size */
    override fun finish() = finish(handle)

    override fun close() {
        close(handle)
        handle = 0
    }

    enum class Container(val extension: String, val mimeType: String) {
        // ordinals are passed to native code
        MATROSKA("mkv", "video/x-matroska"),
        WEBM("webm", "video/webm"),
        MP4("mp4", "video/mp4"),
    }

    companion object {
        const val SAMPLE_RATE = 48000

        /** SVT-AV1 is built for 64-bit architectures only */
        val isAvailable by lazy {
            runCatching {
                app.zxtune.core.jni.Api.instance()
                isSupported()
            }.getOrDefault(false)
        }

        @JvmStatic
        private external fun isSupported(): Boolean

        @JvmStatic
        private external fun create(
            fd: Int,
            format: Int,
            width: Int,
            height: Int,
            fps: Int,
            videoParams: String,
            audioBitrate: Int,
            title: String,
            author: String,
        ): Long

        @JvmStatic
        private external fun addAudio(handle: Long, samples: ShortArray, frames: Int)

        @JvmStatic
        private external fun addFrame(handle: Long, rgba: ByteBuffer, stride: Int)

        @JvmStatic
        private external fun finish(handle: Long): Long

        @JvmStatic
        private external fun size(handle: Long): Long

        @JvmStatic
        private external fun close(handle: Long)
    }
}
