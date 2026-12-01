/**
 * @file
 * @brief Oscilloscope frames on demand for video export
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.ui.views

import android.content.Context
import android.graphics.Canvas
import app.zxtune.playback.Visualizer

/**
 * The same data pump as on screen (see [ScopeFeed]), stepped by exporter for each video frame, and software renderer
 */
class ExportScope(context: Context, filterSettings: FilterSettings) {
    private val renderer = ScopeCanvasRenderer(context, filterSettings)
    private val feed = ScopeFeed(context, renderer)

    fun configure(
        source: Visualizer,
        width: Int,
        height: Int,
        windowMs: Int,
        gainPercent: Int,
        showFilter: Boolean,
        gauges: GaugesExchange,
    ) {
        gauges.isEnabled = true
        feed.gauges = gauges
        feed.windowMs = windowMs
        feed.showFilter = showFilter
        feed.setSize(width, height)
        feed.source = source
        renderer.gainPercent = gainPercent
        // the first request reads voices layout only
        renderer.target = null
        feed.step(0)
    }

    fun render(target: Canvas, nanos: Long) {
        renderer.target = target
        feed.step(nanos)
        renderer.target = null
    }

    fun release() = renderer.release()
}
