/**
 * @file
 * @brief Oscilloscope frames on demand for video export
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.ui.views

import android.content.Context
import android.graphics.Canvas
import app.zxtune.playback.Visualizer
import java.nio.ByteBuffer

/**
 * The same data pump as on screen (see [ScopeFeed]), stepped by exporter for each video frame. Pictures are rendered by
 * Vulkan into memory when available (GPU works while CPU draws other parts), else by software canvas.
 */
class ExportScope(private val context: Context, private val filterSettings: FilterSettings) {
    private val canvasRenderer = ScopeCanvasRenderer(context, filterSettings)
    private var vulkan: ScopeVulkanExport? = null
    private val feed = ScopeFeed(context) { frame -> vulkan?.onFrame(frame) ?: canvasRenderer.onFrame(frame) }

    /** Pictures are rendered by GPU, see [start] and [finish] */
    val isVulkan
        get() = vulkan != null

    fun configure(
        source: Visualizer,
        width: Int,
        height: Int,
        windowMs: Int,
        gainPercent: Int,
        showFilter: Boolean,
        gauges: GaugesExchange,
    ) {
        if (width > 0 && height > 0) {
            vulkan = ScopeVulkanExport.create(context, width, height, filterSettings)?.also { it.gainPercent = gainPercent }
        }
        gauges.isEnabled = true
        feed.gauges = gauges
        feed.windowMs = windowMs
        feed.showFilter = showFilter
        feed.setSize(width, height)
        feed.source = source
        canvasRenderer.gainPercent = gainPercent
        // the first request reads voices layout only
        canvasRenderer.target = null
        feed.step(0)
    }

    /**
     * Software rendering into [target] (or data update only for null target)
     */
    fun render(target: Canvas?, nanos: Long) {
        canvasRenderer.target = target
        feed.step(nanos)
        canvasRenderer.target = null
    }

    /**
     * GPU rendering: frame's data are requested and picture is started (if [draw]) without waiting
     */
    fun start(nanos: Long, draw: Boolean) {
        val gpu = requireNotNull(vulkan)
        gpu.isRequested = draw
        feed.step(nanos)
        gpu.isRequested = false
    }

    /**
     * Copies started picture into [target] rows at [offset]
     */
    fun finish(target: ByteBuffer, offset: Int, stride: Int) = vulkan?.finish(target, offset, stride)

    fun release() {
        canvasRenderer.release()
        vulkan?.release()
        vulkan = null
    }
}
