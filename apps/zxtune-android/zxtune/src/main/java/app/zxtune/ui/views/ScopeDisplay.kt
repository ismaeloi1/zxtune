/**
 * @file
 * @brief Oscilloscope rendering backends common interface and helpers
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.ui.views

import android.os.Build
import android.view.Surface
import android.view.View
import androidx.core.view.ViewCompat
import app.zxtune.playback.Visualizer
import app.zxtune.ui.findWindow
import app.zxtune.ui.maxRefreshRate
import app.zxtune.ui.requestRefreshRate
import app.zxtune.ui.resetRefreshRate
import app.zxtune.ui.voteFrameRate
import kotlin.math.abs
import kotlin.math.exp

/**
 * Oscilloscope view regardless of rendering backend
 */
interface ScopeDisplay {
    val source: Visualizer?

    /**
     * Displayed duration of waveforms, as corrscope's render_ms
     */
    var windowMs: Int

    /**
     * Visual amplification in percents, [OscilloscopeView.AUTO_GAIN] for automatic per-voice gain
     */
    var gainPercent: Int

    /**
     * Frames per second limit, 0 for display refresh rate
     */
    var maxFps: Int

    /**
     * Receiver of dashboard gauges requested together with waveforms
     */
    var gauges: GaugesExchange?

    /**
     * Filter response of chips (see [FilterScene]) is displayed instead of waveforms if supported by source
     */
    var showFilter: Boolean

    /**
     * Emulation settings for filter response
     */
    var filterSettings: FilterSettings

    /**
     * Called on UI thread when support of filter response by source is changed
     */
    var onFilterSupport: ((Boolean) -> Unit)?

    /**
     * @param src source of data or null to stop updating (last picture is kept)
     * @param isLive false to display single picture from source (e.g. paused playback)
     */
    fun setSource(src: Visualizer?, isLive: Boolean = true)

    /**
     * @return rendering statistics: real fps, frame interval, drawing time, data request time
     */
    fun getStatistics(): String
}

/**
 * Animation is active only while there's data source and visible surface: then the highest allowed refresh rate
 * is voted for, else the vote is cleared to let display slow down.
 */
internal class ScopeActivity(private val view: View, private val feed: ScopeFeed) {
    var surface: Surface? = null
        set(value) {
            field = value
            update()
        }
    var isLive = true
    private var isActive = false

    fun update() {
        val visible = feed.source != null && surface != null && ViewCompat.isAttachedToWindow(view)
        val active = visible && isLive
        feed.setRunning(active)
        if (visible && !active) {
            feed.updateOnce()
        }
        if (active) {
            val fps = feed.maxFps
            // vote is not changed if already active with the same limit, each call may cause mode switch
            if (!isActive || fps != votedFps) {
                view.context.findWindow()?.requestRefreshRate(fps)
                surface?.voteFrameRate(if (fps > 0) fps.toFloat() else maxDisplayRate())
                votedFps = fps
            }
        } else if (isActive) {
            view.context.findWindow()?.resetRefreshRate()
            surface?.voteFrameRate(0f)
        }
        isActive = active
    }

    private var votedFps = -1

    fun detach() {
        feed.setRunning(false)
        if (isActive) {
            view.context.findWindow()?.resetRefreshRate()
            isActive = false
        }
    }

    private fun maxDisplayRate() = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.JELLY_BEAN_MR1) {
        view.display?.maxRefreshRate()
    } else {
        null
    } ?: 60f
}

/**
 * Automatic gain follows peak level: immediate attack to avoid clipping,
 * slow release to avoid visible pumping. Limited to not amplify noise of silent voices
 */
internal class AutoGain {
    private val smoothedPeaks = FloatArray(ScopeFeed.MAX_CHANNELS)
    private val lastNanos = LongArray(ScopeFeed.MAX_CHANNELS)

    /**
     * @param nanos time of frame, release is timed by it to not depend on frame rate (60..165Hz displays, export)
     */
    fun of(chan: Int, samples: ShortArray, offset: Int, points: Int, fixedPercent: Int, nanos: Long): Float {
        if (fixedPercent != OscilloscopeView.AUTO_GAIN) {
            return fixedPercent / 100f
        }
        var peak = 0
        for (idx in 0 until points) {
            peak = maxOf(peak, abs(samples[offset + idx].toInt()))
        }
        val level = peak / 32768f
        val prev = smoothedPeaks[chan]
        val release = releaseFactor(nanos - lastNanos[chan], lastNanos[chan] != 0L)
        lastNanos[chan] = nanos
        val smoothed = if (level > prev) level else prev + (level - prev) * release
        smoothedPeaks[chan] = smoothed
        return (TARGET / maxOf(smoothed, TARGET / MAX)).coerceAtLeast(1f)
    }

    internal companion object {
        const val TARGET = 0.9f
        const val MAX = 8f

        // exponential release, ~0.5s to rise (was 0.04 per frame at 120Hz), see vulkan/renderer.cpp
        private const val RELEASE_TAU_NS = 204_000_000.0
        private const val NOMINAL_FRAME_NS = 8_333_333L

        // long pauses (e.g. seeking or stopped animation) don't reset level at once
        private const val MAX_FRAME_NS = 250_000_000L

        fun releaseFactor(elapsedNanos: Long, hasPrevious: Boolean): Float {
            val dt = if (hasPrevious && elapsedNanos > 0) minOf(elapsedNanos, MAX_FRAME_NS) else NOMINAL_FRAME_NS
            return (1.0 - exp(-dt / RELEASE_TAU_NS)).toFloat()
        }
    }
}
