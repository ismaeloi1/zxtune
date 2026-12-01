/**
 * @file
 * @brief Parallel export: video chunks and their assembly (see src/media/video_export.h)
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.export

import java.nio.ByteBuffer

/**
 * Encoded pictures of the frames range into intermediate file, joined by [assemble]
 */
class JniVideoChunk(path: String, width: Int, height: Int, fps: Int, videoParameters: String) : FrameSink {

    private var handle = create(path, width, height, fps, videoParameters)

    // audio of chunks is stored separately as raw samples
    override fun addAudio(samples: ShortArray, frames: Int) = Unit

    override fun addFrame(rgba: ByteBuffer, stride: Int) = addFrame(handle, rgba, stride)

    override val size
        get() = size(handle)

    override fun finish() = finish(handle)

    override fun close() {
        close(handle)
        handle = 0
    }

    companion object {
        /**
         * @param fd output, owned by native code
         * @param audio raw interleaved stereo samples of the whole track at [JniVideoExport.SAMPLE_RATE]
         * @return file size
         */
        fun assemble(
            fd: Int,
            container: JniVideoExport.Container,
            width: Int,
            height: Int,
            fps: Int,
            audioBitrate: Int,
            title: String,
            author: String,
            chunks: Array<String>,
            audio: String,
        ) = assemble(fd, container.ordinal, width, height, fps, audioBitrate, title, author, chunks, audio)

        @JvmStatic
        private external fun create(path: String, width: Int, height: Int, fps: Int, videoParams: String): Long

        @JvmStatic
        private external fun addFrame(handle: Long, rgba: ByteBuffer, stride: Int)

        @JvmStatic
        private external fun finish(handle: Long): Long

        @JvmStatic
        private external fun size(handle: Long): Long

        @JvmStatic
        private external fun close(handle: Long)

        @JvmStatic
        private external fun assemble(
            fd: Int,
            format: Int,
            width: Int,
            height: Int,
            fps: Int,
            audioBitrate: Int,
            title: String,
            author: String,
            chunks: Array<String>,
            audio: String,
        ): Long
    }
}

/**
 * Consumer of pictures and sound, used on encoder's thread only
 */
interface FrameSink : AutoCloseable {
    fun addAudio(samples: ShortArray, frames: Int)

    fun addFrame(rgba: ByteBuffer, stride: Int)

    val size: Long

    /** @return final size */
    fun finish(): Long
}
