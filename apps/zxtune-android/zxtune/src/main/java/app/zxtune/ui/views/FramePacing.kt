/**
 * @file
 * @brief Frames pacing by display refresh periods
 */
package app.zxtune.ui.views

import kotlin.math.ceil
import kotlin.math.roundToInt

/**
 * Frames are presented each whole number of display refresh periods, so limited rate stays even at any refresh rate
 * (e.g. 60fps limit on 165Hz display is 55fps of 3 periods instead of uneven 2 and 3 periods mix).
 */
internal object FramePacing {
    const val NANOS = 1_000_000_000L

    /**
     * @param maxFps frames per second limit, 0 for each refresh
     * @return refresh periods per frame to not exceed [maxFps]
     */
    fun periodsNotExceeding(vsyncNanos: Long, maxFps: Int): Int = if (maxFps <= 0 || vsyncNanos <= 0) {
        1
    } else {
        // tolerance for jittered period measurements and rates like 59.94
        ceil(NANOS.toDouble() / maxFps / vsyncNanos - RATE_TOLERANCE).toInt().coerceAtLeast(1)
    }

    /**
     * @return refresh periods per frame for rate closest to [fps]
     */
    fun periodsNearest(vsyncNanos: Long, fps: Int): Int = if (fps <= 0 || vsyncNanos <= 0) {
        1
    } else {
        (NANOS.toDouble() / fps / vsyncNanos).roundToInt().coerceAtLeast(1)
    }

    /**
     * Minimal interval between vsync timestamps of presented frames: half of period is allowed for timestamps jitter
     */
    fun minInterval(vsyncNanos: Long, periods: Int) = periods * vsyncNanos - vsyncNanos / 2

    fun vsyncNanos(refreshRate: Float) = if (refreshRate >= MIN_RATE) (NANOS / refreshRate).toLong() else DEFAULT_VSYNC_NS

    const val DEFAULT_VSYNC_NS = 16_666_667L
    private const val MIN_RATE = 10f
    private const val RATE_TOLERANCE = 0.05
}
