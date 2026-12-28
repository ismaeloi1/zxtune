/**
 * @file
 * @brief Software oscilloscope rendering for video export
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.ui.views

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path

/**
 * Draws frames of [ScopeFeed] as GPU backends do (static background, white traces and filter response shapes),
 * but on canvas, so pictures do not depend on device's GPU and may be rendered faster than real time.
 */
internal class ScopeCanvasRenderer(private val context: Context, var filterSettings: FilterSettings) : ScopeFeed.Sink {

    private val labelTextSize = OscilloscopeView.labelTextSize(context)
    private val filterResources = FilterResources.of(context)
    private val filterScene = FilterScene(filterResources).apply { settings = filterSettings }
    private val shapes = ScopeShapes()
    private val gain = AutoGain()
    private val traces = FloatArray(ScopeFeed.MAX_CHANNELS * 4)
    private val path = Path()
    private val tracePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE
        // antialiased hairline: 3 times cheaper than stroking of 1.5px path, the slowest part of export picture
        strokeWidth = 0f
        style = Paint.Style.STROKE
        strokeJoin = Paint.Join.ROUND
    }
    private val backgroundPaint = Paint().apply { color = Color.WHITE }
    private var layout: FilterLayout? = null
    private var background: Bitmap? = null
    private var generation = -1

    var gainPercent = OscilloscopeView.AUTO_GAIN

    /** Target of the next frame, of feed's size */
    var target: Canvas? = null

    override fun onFrame(frame: ScopeFeed.Frame): Boolean {
        val canvas = target ?: return false
        val grid = frame.grid ?: return false
        val filter = if (frame.isFilter) {
            if (frame.generation != generation || layout == null) {
                layout = FilterLayout.of(
                    context,
                    frame.width,
                    frame.height,
                    frame.voicesLayout,
                    grid,
                    labelTextSize,
                    filterResources,
                    filterSettings.withWaves,
                    filterSettings.filterShare,
                )
            }
            layout?.also {
                filterScene.settings = filterSettings
                filterScene.build(it, frame.gauges, frame.gaugesCount, frame.status, frame.nanos, frame.isLive, shapes)
            }
        } else {
            shapes.clear()
            null
        }
        if (frame.generation != generation || background?.width != frame.width || background?.height != frame.height) {
            background?.recycle()
            background = Bitmap.createBitmap(frame.width, frame.height, Bitmap.Config.ALPHA_8).also {
                filter?.drawBackground(it) ?: grid.drawBackground(it, labelTextSize)
            }
            generation = frame.generation
        }
        canvas.drawColor(Color.BLACK)
        background?.let { canvas.drawBitmap(it, 0f, 0f, backgroundPaint) }
        val channels = if (filter != null) {
            minOf(frame.channels, filter.traces(traces))
        } else {
            grid.traces(frame.width, frame.height, labelTextSize, traces)
            minOf(frame.channels, grid.channels)
        }
        for (chan in 0 until channels) {
            drawChannel(canvas, frame, chan)
        }
        filter?.let { ScopeShapesCanvas.draw(canvas, shapes, it.atlas.bitmap) }
        return true
    }

    private fun drawChannel(canvas: Canvas, frame: ScopeFeed.Frame, chan: Int) {
        val left = traces[chan * 4]
        val width = traces[chan * 4 + 1]
        val center = traces[chan * 4 + 2]
        val ampl = traces[chan * 4 + 3]
        val points = frame.points
        if (points < 2 || width <= 0f) {
            return
        }
        val offset = chan * points
        val scale = gain.of(chan, frame.samples, offset, points, gainPercent, frame.nanos)
        val step = width / (points - 1)
        path.rewind()
        for (idx in 0 until points) {
            // amplified peaks are limited by voice's cell
            val value = (frame.samples[offset + idx] * scale / 32768f).coerceIn(-1f, 1f)
            val x = left + step * idx
            val y = center - ampl * value
            if (idx == 0) path.moveTo(x, y) else path.lineTo(x, y)
        }
        canvas.drawPath(path, tracePaint)
    }

    fun release() {
        background?.recycle()
        background = null
    }
}
