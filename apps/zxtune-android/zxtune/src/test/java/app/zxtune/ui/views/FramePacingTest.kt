package app.zxtune.ui.views

import kotlin.random.Random
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Animation at any display refresh rate (60, 90, 120, 144 and 165Hz panels): limited rates are paced by whole
 * refresh periods (no uneven frames), time based smoothing doesn't depend on frame rate.
 */
class FramePacingTest {
    private fun vsync(hz: Double) = (1e9 / hz).toLong()

    @Test
    fun `periods not exceeding limit`() {
        // limit to periods per frame for each refresh rate
        val expected = mapOf(
            60.0 to mapOf(0 to 1, 30 to 2, 60 to 1, 90 to 1, 120 to 1, 144 to 1, 165 to 1),
            59.94 to mapOf(0 to 1, 30 to 2, 60 to 1),
            90.0 to mapOf(0 to 1, 30 to 3, 60 to 2, 90 to 1, 120 to 1),
            120.0 to mapOf(0 to 1, 30 to 4, 60 to 2, 90 to 2, 120 to 1, 144 to 1, 165 to 1),
            144.0 to mapOf(0 to 1, 30 to 5, 60 to 3, 90 to 2, 120 to 2, 144 to 1, 165 to 1),
            165.0 to mapOf(0 to 1, 30 to 6, 60 to 3, 90 to 2, 120 to 2, 144 to 2, 165 to 1),
        )
        for ((hz, limits) in expected) {
            for ((fps, periods) in limits) {
                assertEquals("$fps fps at $hz Hz", periods, FramePacing.periodsNotExceeding(vsync(hz), fps))
                assertTrue(fps == 0 || hz / periods <= fps + 1)
            }
        }
        // measured period is a bit shorter or longer than nominal one
        assertEquals(1, FramePacing.periodsNotExceeding(vsync(165.3), 165))
        assertEquals(2, FramePacing.periodsNotExceeding(vsync(120.4), 60))
        assertEquals(3, FramePacing.periodsNotExceeding(vsync(164.8), 55))
    }

    // presented frames of vsync train with jittered timestamps by pacing rule of ScopeFeed
    private fun presentedIntervals(hz: Double, periods: Int, seconds: Double = 2.0): List<Long> {
        val random = Random(hz.toInt() * 31 + periods)
        val period = vsync(hz)
        val minInterval = FramePacing.minInterval(period, periods)
        var last = 0L
        val result = ArrayList<Long>()
        for (idx in 1..(seconds * hz).toInt()) {
            val time = idx * period + random.nextLong(-period / 5, period / 5)
            if (last == 0L || time - last >= minInterval) {
                if (last != 0L) {
                    result.add(time - last)
                }
                last = time
            }
        }
        return result
    }

    @Test
    fun `limited rate is even`() {
        for (hz in doubleArrayOf(60.0, 90.0, 120.0, 144.0, 165.0)) {
            for (fps in intArrayOf(0, 30, 60, 90, 120, 144, 165)) {
                val periods = FramePacing.periodsNotExceeding(vsync(hz), fps)
                val intervals = presentedIntervals(hz, periods)
                val period = vsync(hz)
                // each frame is presented after exactly [periods] refreshes despite of timestamps jitter
                for (interval in intervals) {
                    assertEquals("$fps fps at $hz Hz", periods.toLong(), (interval + period / 2) / period)
                }
            }
        }
    }

    @Test
    fun `dashboard rate`() {
        val rates = mapOf(60.0 to 60, 90.0 to 45, 120.0 to 60, 144.0 to 72, 165.0 to 55)
        for ((hz, fps) in rates) {
            val period = vsync(hz)
            val periods = FramePacing.periodsNearest(period, 60)
            assertEquals("at $hz Hz", fps, (hz / periods).toInt())
            assertEquals(FramePacing.minInterval(period, periods), SidDashboardView.redrawInterval(period))
        }
    }

    @Test
    fun `vsync of refresh rate`() {
        assertEquals(6_060_606L, FramePacing.vsyncNanos(165f), 1L)
        assertEquals(FramePacing.DEFAULT_VSYNC_NS, FramePacing.vsyncNanos(0f))
    }

    private fun assertEquals(expected: Long, actual: Long, delta: Long) = assertTrue("$expected != $actual", kotlin.math.abs(expected - actual) <= delta)

    // gain of channel after loud part followed by quiet part of [quietSeconds]
    private fun gainAfterRelease(hz: Double, quietSeconds: Double): Float {
        val gain = AutoGain()
        val loud = ShortArray(16) { 30000 }
        val quiet = ShortArray(16) { 3000 }
        val period = vsync(hz)
        var time = period
        repeat((0.2 * hz).toInt()) {
            gain.of(0, loud, 0, loud.size, OscilloscopeView.AUTO_GAIN, time)
            time += period
        }
        var result = 0f
        repeat((quietSeconds * hz).toInt()) {
            result = gain.of(0, quiet, 0, quiet.size, OscilloscopeView.AUTO_GAIN, time)
            time += period
        }
        return result
    }

    @Test
    fun `auto gain release does not depend on frame rate`() {
        for (seconds in doubleArrayOf(0.1, 0.25, 0.5, 1.0)) {
            val reference = gainAfterRelease(120.0, seconds)
            for (hz in doubleArrayOf(30.0, 60.0, 90.0, 144.0, 165.0)) {
                val gain = gainAfterRelease(hz, seconds)
                assertTrue("$hz Hz after $seconds s: $gain vs $reference", kotlin.math.abs(gain - reference) < 0.06f * reference)
            }
        }
        // was 0.04 per frame at 120Hz
        val factor = AutoGain.releaseFactor(8_333_333L, true)
        assertTrue("$factor", kotlin.math.abs(factor - 0.04f) < 0.001f)
        // long pause
        assertTrue(AutoGain.releaseFactor(10_000_000_000L, true) < 0.75f)
        assertTrue(kotlin.math.abs(AutoGain.releaseFactor(0L, false) - factor) < 1e-6f)
    }
}
