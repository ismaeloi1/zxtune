/**
 * @file
 * @brief Vulkan oscilloscope rendering into memory for video export
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.ui.views

import android.content.Context
import android.graphics.Bitmap
import app.zxtune.Logger
import java.nio.ByteBuffer

private val LOG = Logger("ScopeVulkanExport")

/**
 * The same GPU renderer as on screen (see [VulkanOscilloscopeView]) draws into memory. Picture is started by frame
 * of [ScopeFeed] and finished after the other parts of video picture are drawn on CPU.
 */
internal class ScopeVulkanExport private constructor(
    private val context: Context,
    private val handle: Long,
    private val filterScene: FilterScene,
) : ScopeFeed.Sink {

    private val labelTextSize = OscilloscopeView.labelTextSize(context)
    private val filterResources = FilterResources.of(context)
    private var uploadedGeneration = -1
    private var background: Bitmap? = null
    private var backgroundPixels: ByteBuffer? = null
    private var atlasPixels: ByteBuffer? = null
    private val traces = FloatArray(ScopeFeed.MAX_CHANNELS * 4)
    private var filterLayout: FilterLayout? = null
    private var filterChannels = 0
    private val shapes = ScopeShapes()
    private var isStarted = false

    var gainPercent = OscilloscopeView.AUTO_GAIN

    /** Picture is requested for the next frame */
    var isRequested = false

    override fun onFrame(frame: ScopeFeed.Frame): Boolean {
        if (!isRequested) {
            return false
        }
        val grid = frame.grid ?: return false
        if (frame.generation != uploadedGeneration && !upload(frame, grid)) {
            throw IllegalStateException("Failed to upload oscilloscope data")
        }
        val layout = filterLayout?.takeIf { frame.isFilter }
        if (layout != null) {
            filterScene.build(layout, frame.gauges, frame.gaugesCount, frame.status, frame.nanos, frame.isLive, shapes)
        } else {
            shapes.clear()
        }
        val channels = if (layout != null) minOf(frame.channels, filterChannels) else frame.channels
        check(
            VulkanScopeNative.startOffscreen(
                handle,
                frame.samples,
                channels,
                frame.points,
                gainPercent,
                shapes.data,
                shapes.count,
                frame.nanos,
            ) == 0,
        ) { "Failed to render oscilloscope" }
        isStarted = true
        return true
    }

    /**
     * Copies picture started by the last frame into [target] at [offset], nothing if there was no picture
     */
    fun finish(target: ByteBuffer, offset: Int, stride: Int) {
        if (isStarted) {
            isStarted = false
            check(VulkanScopeNative.finishOffscreen(handle, target, offset, stride) == 0) { "Failed to read oscilloscope" }
        }
    }

    // Layout or displayed mode is changed, so static data is updated (as on screen)
    private fun upload(frame: ScopeFeed.Frame, grid: ScopeGrid): Boolean {
        val width = frame.width
        val height = frame.height
        val bitmap = background?.takeIf { it.width == width && it.height == height }
            ?: Bitmap.createBitmap(width, height, Bitmap.Config.ALPHA_8).also {
                background?.recycle()
                background = it
            }
        val layout = if (frame.isFilter) {
            FilterLayout.of(
                context,
                width,
                height,
                frame.voicesLayout,
                grid,
                labelTextSize,
                filterResources,
                filterScene.settings.withWaves,
                filterScene.settings.filterShare,
            )
        } else {
            null
        }
        filterLayout = layout
        if (layout != null) {
            layout.drawBackground(bitmap)
            val atlas = layout.atlas.bitmap
            val atlasData = copyPixels(atlas, atlasPixels).also { atlasPixels = it }
            if (VulkanScopeNative.setAtlas(handle, atlasData, atlas.width, atlas.height, atlas.rowBytes) != 0) {
                return false
            }
        } else {
            grid.drawBackground(bitmap, labelTextSize)
        }
        val pixels = copyPixels(bitmap, backgroundPixels).also { backgroundPixels = it }
        val channels = if (layout != null) {
            layout.traces(traces).also { filterChannels = it }
        } else {
            grid.traces(width, height, labelTextSize, traces)
            grid.channels
        }.coerceAtMost(ScopeFeed.MAX_CHANNELS)
        if (VulkanScopeNative.setBackground(handle, pixels, width, height, bitmap.rowBytes) != 0 ||
            VulkanScopeNative.setTraces(handle, traces, channels, width, height) != 0
        ) {
            return false
        }
        uploadedGeneration = frame.generation
        return true
    }

    private fun copyPixels(bitmap: Bitmap, reused: ByteBuffer?): ByteBuffer {
        val size = bitmap.rowBytes * bitmap.height
        val pixels = reused?.takeIf { it.capacity() == size } ?: ByteBuffer.allocateDirect(size)
        pixels.rewind()
        bitmap.copyPixelsToBuffer(pixels)
        return pixels
    }

    fun release() {
        VulkanScopeNative.destroy(handle)
        background?.recycle()
        background = null
    }

    companion object {
        /**
         * @return null if Vulkan is not available, then canvas rendering is used
         */
        fun create(context: Context, width: Int, height: Int, filterSettings: FilterSettings): ScopeVulkanExport? {
            if (!VulkanScopeNative.isLoaded) {
                return null
            }
            val handle = runCatching {
                VulkanScopeNative.createOffscreen(width, height, null, null, null, null)
            }.getOrDefault(0L)
            if (handle == 0L) {
                LOG.d { "Vulkan is not available for export" }
                return null
            }
            val scene = FilterScene(FilterResources.of(context)).apply { settings = filterSettings }
            return ScopeVulkanExport(context, handle, scene)
        }
    }
}
