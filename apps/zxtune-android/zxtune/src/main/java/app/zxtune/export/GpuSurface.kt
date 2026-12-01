/**
 * @file
 * @brief GPU rendering of canvas drawing into memory
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.export

import android.graphics.Canvas
import android.graphics.HardwareRenderer
import android.graphics.PixelFormat
import android.graphics.RenderNode
import android.hardware.HardwareBuffer
import android.media.ImageReader
import androidx.annotation.RequiresApi
import app.zxtune.Logger
import java.nio.ByteBuffer

private val LOG = Logger(GpuSurface::class.java.name)

/**
 * The same drawing code as for software canvas is recorded and rendered by UI's GPU engine (HWUI) into image
 * readable by CPU: software rasterization of antialiased traces and texts was the slowest stage of export.
 */
@RequiresApi(29)
internal class GpuSurface private constructor(private val width: Int, private val height: Int) : AutoCloseable {

    private val reader = ImageReader.newInstance(
        width,
        height,
        PixelFormat.RGBA_8888,
        IMAGES,
        HardwareBuffer.USAGE_CPU_READ_OFTEN or HardwareBuffer.USAGE_GPU_COLOR_OUTPUT,
    )
    private val node = RenderNode("export").apply { setPosition(0, 0, width, height) }
    private val renderer = HardwareRenderer().apply {
        setContentRoot(node)
        setSurface(reader.surface)
        isOpaque = true
    }

    /**
     * @param target RGBA pixels with stride of width * 4
     */
    fun draw(target: ByteBuffer, block: (Canvas) -> Unit) {
        val canvas = node.beginRecording(width, height)
        try {
            block(canvas)
        } finally {
            node.endRecording()
        }
        renderer.createRenderRequest().setWaitForPresent(true).syncAndDraw()
        val image = checkNotNull(reader.acquireLatestImage()) { "No rendered picture" }
        image.use {
            val plane = it.planes[0]
            val src = plane.buffer
            val rowBytes = width * 4
            target.rewind()
            if (plane.rowStride == rowBytes) {
                src.limit(rowBytes * height)
                target.put(src)
            } else {
                // GPU buffers are aligned by rows
                for (row in 0 until height) {
                    src.limit(row * plane.rowStride + rowBytes)
                    src.position(row * plane.rowStride)
                    target.put(src)
                }
            }
            target.rewind()
        }
    }

    override fun close() {
        renderer.destroy()
        node.discardDisplayList()
        reader.close()
    }

    companion object {
        private const val IMAGES = 2

        fun create(width: Int, height: Int) = runCatching { GpuSurface(width, height) }
            .onFailure { LOG.w(it) { "GPU rendering is not available" } }
            .getOrNull()
    }
}
