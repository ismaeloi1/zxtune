/**
 * @file
 * @brief Offscreen picture of visualization for video export
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.export

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.util.TypedValue
import android.view.View
import androidx.core.content.ContextCompat
import app.zxtune.R
import app.zxtune.playback.Visualizer
import app.zxtune.ui.OscilloscopeSettings
import app.zxtune.ui.views.ExportScope
import app.zxtune.ui.views.ScopePanelLayout
import app.zxtune.ui.views.SidDashboardView
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * Text of now playing information block drawn below visualization
 */
class FooterInfo(
    val title: String,
    val author: String,
    /** Chips, format and technical lines, see [VideoPart.DETAILS] */
    val details: List<String>,
    /** Total length for progress bar, ms */
    val durationMs: Long,
)

/**
 * Composes pictures of the same layout as now playing screen: oscilloscope at the top (16:9 scaled by user's
 * setting), chip's dashboard below and information block at the bottom, each part only if checked by user.
 * @param panelWidth,panelHeight size of visualization panel at the moment of export start (respects user's layout)
 * @param hasDashboard dashboard is displayed on screen (else oscilloscope takes the whole panel)
 */
internal class FrameComposer(
    private val context: Context,
    panelWidth: Int,
    panelHeight: Int,
    private val parts: Set<VideoPart>,
    private val info: FooterInfo,
    private val visual: OscilloscopeSettings.Snapshot,
    hasDashboard: Boolean,
) {
    private val showScope = VideoPart.OSCILLOSCOPE in parts
    private val showDashboard = VideoPart.DASHBOARD in parts && hasDashboard
    private val density = context.resources.displayMetrics.density
    private val footerHeight = footerHeight()

    /** Even sizes as required by 4:2:0 subsampling, multiple of 8 for encoder efficiency */
    val width = panelWidth and 7.inv()

    // rounded up, so the information block always fits
    val height = (maxOf((if (showScope || showDashboard) panelHeight else 0) + footerHeight, MIN_HEIGHT) + 7) and 7.inv()
    private val panelHeight = height - footerHeight

    private val scope = ExportScope(context, visual.filterSettings)
    private val dashboard = SidDashboardView(context).also {
        it.showInfo = false
        it.waveWindowMs = visual.waveWindowMs
        it.visibility = if (showDashboard) View.VISIBLE else View.GONE
    }
    private val scopeHolder = View(context)
    private val panel = ScopePanelLayout(context).also {
        it.topScale = visual.topScale
        it.addView(scopeHolder)
        it.addView(dashboard)
        it.measure(exactly(width), exactly(this.panelHeight))
        it.layout(0, 0, width, this.panelHeight)
        // dashboard alone takes the whole panel
        if (!showScope && showDashboard) {
            dashboard.measure(exactly(width), exactly(this.panelHeight))
            dashboard.layout(0, 0, width, this.panelHeight)
        }
    }

    private val picture = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
    private val canvas = Canvas(picture)

    /** RGBA bytes of the last composed picture */
    val pixels: ByteBuffer = ByteBuffer.allocateDirect(width * height * 4).order(ByteOrder.nativeOrder())
    val stride = width * 4

    private val background = ContextCompat.getColor(context, R.color.lhuna_surface_1)
    private val titlePaint = textPaint(20f, ContextCompat.getColor(context, R.color.lhuna_text_1), Typeface.DEFAULT_BOLD)
    private val authorPaint = textPaint(14f, ContextCompat.getColor(context, R.color.lhuna_text_2))
    private val detailsPaint = textPaint(12f, ContextCompat.getColor(context, R.color.lhuna_text_3), Typeface.MONOSPACE)
    private val timePaint = textPaint(12f, ContextCompat.getColor(context, R.color.lhuna_text_2), Typeface.MONOSPACE)
    private val barPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = ContextCompat.getColor(context, R.color.lhuna_outline) }
    private val progressPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = ContextCompat.getColor(context, R.color.lhuna_accent) }

    fun configure(source: Visualizer) {
        scope.configure(
            source,
            scopeHolder.width,
            scopeHolder.height,
            visual.windowMs,
            visual.gainPercent,
            visual.showFilter,
            dashboard.exchange,
        )
    }

    /** Total time of oscilloscope (GPU submission and readback) and of other parts, ns */
    var scopeNanos = 0L
        private set
    var dashboardNanos = 0L
        private set

    /**
     * Picture of the moment rendered so far
     * @param nanos time of frame, for animations
     */
    fun compose(nanos: Long, positionMs: Long, target: ByteBuffer = pixels) {
        val start = System.nanoTime()
        if (scope.isVulkan) {
            // GPU draws oscilloscope while CPU draws the rest, then its rows replace the empty area
            scope.start(nanos, showScope)
            val scopeEnd = System.nanoTime()
            drawParts(canvas, nanos, positionMs)
            target.rewind()
            picture.copyPixelsToBuffer(target)
            val partsEnd = System.nanoTime()
            if (showScope) {
                scope.finish(target, (scopeHolder.top * width + scopeHolder.left) * 4, stride)
            }
            target.rewind()
            val end = System.nanoTime()
            scopeNanos += (scopeEnd - start) + (end - partsEnd)
            dashboardNanos += partsEnd - scopeEnd
        } else {
            canvas.drawColor(Color.BLACK)
            canvas.save()
            canvas.translate(scopeHolder.left.toFloat(), scopeHolder.top.toFloat())
            // data are requested anyway: dashboard gauges come with waveforms, so hidden oscilloscope is clipped out
            canvas.clipRect(0, 0, if (showScope) scopeHolder.width else 0, if (showScope) scopeHolder.height else 0)
            scope.render(canvas, nanos)
            canvas.restore()
            val scopeEnd = System.nanoTime()
            drawParts(canvas, nanos, positionMs)
            target.rewind()
            picture.copyPixelsToBuffer(target)
            target.rewind()
            scopeNanos += scopeEnd - start
            dashboardNanos += System.nanoTime() - scopeEnd
        }
    }

    /** Rendered by Vulkan */
    val isHardware
        get() = scope.isVulkan

    // everything except of oscilloscope
    private fun drawParts(canvas: Canvas, nanos: Long, positionMs: Long) {
        if (scope.isVulkan) {
            canvas.drawColor(Color.BLACK)
        }
        if (dashboard.visibility == View.VISIBLE) {
            dashboard.testFrameNanos = nanos
            canvas.save()
            canvas.translate(dashboard.left.toFloat(), dashboard.top.toFloat())
            canvas.clipRect(0, 0, dashboard.width, dashboard.height)
            dashboard.draw(canvas)
            canvas.restore()
        }
        if (footerHeight > 0) {
            drawFooter(canvas, positionMs)
        }
    }

    // texts don't change: drawn once, then only progress is drawn per frame
    private val footerStatic by lazy {
        Bitmap.createBitmap(width, maxOf(footerHeight, 1), Bitmap.Config.ARGB_8888).also { bitmap ->
            val canvas = Canvas(bitmap)
            canvas.drawColor(background)
            val left = PADDING_DP * density
            var y = PADDING_DP * density
            fun line(text: String, paint: Paint) {
                y -= paint.ascent()
                canvas.drawText(ellipsize(text, paint, width - 2 * left), left, y, paint)
                y += paint.descent() + LINE_GAP_DP * density
            }
            if (VideoPart.DETAILS in parts) {
                info.details.take(MAX_DETAILS).forEach { line(it, detailsPaint) }
            }
            if (VideoPart.TITLE in parts) {
                line(info.title, titlePaint)
            }
            if (VideoPart.AUTHOR in parts && info.author.isNotEmpty()) {
                line(info.author, authorPaint)
            }
        }
    }
    private val barRect = RectF()
    private val totalTime by lazy { formatTime(info.durationMs) }
    private var elapsedSecond = -1L
    private var elapsedTime = ""

    private fun drawFooter(canvas: Canvas, positionMs: Long) {
        val top = panelHeight.toFloat()
        canvas.drawBitmap(footerStatic, 0f, top, null)
        if (VideoPart.PROGRESS !in parts) {
            return
        }
        // progress bar with elapsed and total time, as seek bar
        val left = PADDING_DP * density
        val barY = height - (BAR_BOTTOM_DP * density)
        val radius = BAR_HEIGHT_DP * density / 2
        val right = width - left
        barRect.set(left, barY - radius, right, barY + radius)
        canvas.drawRoundRect(barRect, radius, radius, barPaint)
        val progress = if (info.durationMs > 0) (positionMs.toFloat() / info.durationMs).coerceIn(0f, 1f) else 0f
        barRect.right = left + (right - left) * progress
        canvas.drawRoundRect(barRect, radius, radius, progressPaint)
        val timeY = barY - radius - 4 * density - timePaint.descent()
        val second = positionMs / 1000
        if (second != elapsedSecond) {
            elapsedSecond = second
            elapsedTime = formatTime(positionMs)
        }
        canvas.drawText(elapsedTime, left, timeY, timePaint)
        canvas.drawText(totalTime, right - timePaint.measureText(totalTime), timeY, timePaint)
    }

    private fun footerHeight(): Int {
        if (parts.none { it.isFooter }) {
            return 0
        }
        fun lineHeight(p: Paint) = p.descent() - p.ascent() + LINE_GAP_DP * density
        var h = 2 * PADDING_DP * density
        if (VideoPart.TITLE in parts) {
            h += lineHeight(textPaint(20f, 0))
        }
        if (VideoPart.AUTHOR in parts && info.author.isNotEmpty()) {
            h += lineHeight(textPaint(14f, 0))
        }
        if (VideoPart.DETAILS in parts) {
            h += lineHeight(textPaint(12f, 0)) * info.details.take(MAX_DETAILS).size
        }
        if (VideoPart.PROGRESS in parts) {
            h += BAR_AREA_DP * density
        }
        return h.toInt()
    }

    private fun textPaint(sp: Float, color: Int, typeface: Typeface = Typeface.DEFAULT) = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textSize = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, sp, context.resources.displayMetrics)
        this.color = color
        this.typeface = typeface
    }

    private fun ellipsize(text: String, paint: Paint, maxWidth: Float): String {
        if (paint.measureText(text) <= maxWidth) {
            return text
        }
        val count = paint.breakText(text, true, maxWidth - paint.measureText(ELLIPSIS), null)
        return text.take(count) + ELLIPSIS
    }

    fun release() {
        scope.release()
        picture.recycle()
    }

    private fun exactly(size: Int) = View.MeasureSpec.makeMeasureSpec(size, View.MeasureSpec.EXACTLY)

    private companion object {
        const val PADDING_DP = 12f
        const val LINE_GAP_DP = 2f
        const val BAR_AREA_DP = 40f
        const val BAR_BOTTOM_DP = 14f
        const val BAR_HEIGHT_DP = 4f
        const val MAX_DETAILS = 4

        // encoder's minimum
        const val MIN_HEIGHT = 64
        const val ELLIPSIS = "…"

        fun formatTime(ms: Long): String {
            val sec = ms / 1000
            return "%d:%02d".format(sec / 60, sec % 60)
        }
    }
}
