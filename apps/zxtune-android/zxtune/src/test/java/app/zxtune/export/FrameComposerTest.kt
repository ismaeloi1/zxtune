package app.zxtune.export

import android.graphics.Bitmap
import android.view.ContextThemeWrapper
import androidx.test.core.app.ApplicationProvider
import app.zxtune.R
import app.zxtune.playback.FrameResult
import app.zxtune.playback.Visualizer
import app.zxtune.ui.OscilloscopeSettings
import app.zxtune.ui.views.FilterSettings
import java.io.File
import kotlin.math.PI
import kotlin.math.sin
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/**
 * Pictures of video export as composed offscreen: oscilloscope, dashboard and now playing information. Images are
 * stored in directory from ZXTUNE_SCREENSHOTS environment variable (as export-*.png) for review.
 */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(qualifiers = "w411dp-h915dp-night-xxhdpi")
class FrameComposerTest {

    private val composers = ArrayList<FrameComposer>()

    @After
    fun tearDown() = composers.forEach { it.release() }

    private val ctx = ContextThemeWrapper(ApplicationProvider.getApplicationContext(), R.style.CustomTheme)

    // Mega Drive-like layout: PSG and FM voices with sine waves of different periods
    private class FakeVisualizer : Visualizer {
        var time = 0
        override fun getSpectrum(levels: ByteArray) = 0
        override fun getScope(data: ShortArray, points: Int, windowMs: Int) = 0
        override fun getGauges(data: ByteArray, waveWindowMs: Int) = 0
        override fun getVoiceGauges(data: ByteArray, waveWindowMs: Int) = 0
        override fun getFrame(data: ShortArray, points: Int, windowMs: Int, gauges: ByteArray, gaugesKind: Int, waveWindowMs: Int): Long {
            for (chan in 0 until CHANNELS) {
                for (idx in 0 until points) {
                    data[chan * points + idx] = (12000 * sin(2 * PI * (idx * (chan + 2) + time) / points)).toInt().toShort()
                }
            }
            ++time
            return FrameResult.pack(CHANNELS or (1 shl 16), 0)
        }

        override fun getLayout() = "audio\nSEGA PSG\t1\t2\t3\tNoise\nYM2612\tFM 1\tFM 2\tFM 3\tFM 4\tFM 5\tFM 6"
        override fun getStatus() = "YM2612, SEGA PSG"

        companion object {
            const val CHANNELS = 10
        }
    }

    private val visual = OscilloscopeSettings.Snapshot(
        windowMs = 40,
        gainPercent = 0,
        waveWindowMs = 10,
        showFilter = false,
        filterSettings = FilterSettings(),
        topScale = 1f,
    )

    private val info = FooterInfo(
        title = "Streets of Rage 2 - Go Straight",
        author = "Yuzo Koshiro",
        details = listOf("YM2612 · SEGA PSG → 48 kHz", "Nuked OPN2, Mega Drive model 1"),
        durationMs = 180_000,
    )

    private fun compose(name: String, parts: Set<VideoPart>, width: Int = 1080, height: Int = 1350): FrameComposer {
        val composer = FrameComposer(ctx, width, height, parts, info, visual, true).also { composers += it }
        val src = FakeVisualizer()
        composer.configure(src)
        repeat(3) {
            composer.compose(it * 16_666_667L, 60_000L)
        }
        System.getenv("ZXTUNE_SCREENSHOTS")?.let { dir ->
            File(dir).mkdirs()
            val bitmap = Bitmap.createBitmap(composer.width, composer.height, Bitmap.Config.ARGB_8888)
            composer.pixels.rewind()
            bitmap.copyPixelsFromBuffer(composer.pixels)
            File(dir, "export-$name.png").outputStream().use { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) }
        }
        return composer
    }

    private fun litPixels(composer: FrameComposer, top: Int, bottom: Int): Int {
        val buf = composer.pixels
        var lit = 0
        for (y in top until bottom step 4) {
            for (x in 0 until composer.width step 4) {
                val offset = (y * composer.width + x) * 4
                if ((buf.get(offset).toInt() and 0xff) > 128 || (buf.get(offset + 1).toInt() and 0xff) > 128) {
                    ++lit
                }
            }
        }
        return lit
    }

    @Test
    fun `sizes are aligned for encoder`() {
        val composer = compose("hidden", VISUAL, 1083, 1349)
        assertEquals(1080, composer.width)
        assertEquals(1352, composer.height)
        assertEquals(composer.width * 4, composer.stride)
        assertEquals(composer.width * composer.height * 4, composer.pixels.capacity())
    }

    @Test
    fun `oscilloscope traces are drawn`() {
        val composer = compose("normal", VideoPart.DEFAULT)
        // 16:9 oscilloscope at the top
        assertTrue(litPixels(composer, 0, 1080 * 9 / 16) > 500)
    }

    @Test
    fun `footer adds height`() {
        val hidden = compose("hidden", VISUAL)
        val normal = compose("normal", VideoPart.DEFAULT)
        val expanded = compose("expanded", VideoPart.entries.toSet())
        assertTrue(normal.height > hidden.height)
        assertTrue(expanded.height > normal.height)
        // title text and progress bar
        assertTrue(litPixels(normal, hidden.height, normal.height) > 20)
    }

    @Test
    fun `information only`() {
        val composer = compose("info-only", setOf(VideoPart.TITLE, VideoPart.AUTHOR, VideoPart.PROGRESS))
        assertTrue(composer.height in 64 until 1350 / 2)
        assertTrue(litPixels(composer, 0, composer.height) > 20)
    }

    @Test
    fun `dashboard without oscilloscope takes the panel`() {
        val composer = compose("dashboard-only", setOf(VideoPart.DASHBOARD))
        assertEquals(1352, composer.height)
        // no traces at the top
        assertEquals(0, litPixels(composer, 0, 1080 * 9 / 16))
    }

    // not an assertion: costs of parts on host, to compare with device's numbers
    @Test
    fun `costs of picture parts`() {
        val composer = FrameComposer(ctx, 1080, 1350, VideoPart.DEFAULT, info, visual, true).also { composers += it }
        composer.configure(FakeVisualizer())
        repeat(10) { composer.compose(it * 16_666_667L, 0) }
        val start = System.nanoTime()
        val scope0 = composer.scopeNanos
        val dash0 = composer.dashboardNanos
        val count = 60
        repeat(count) { composer.compose((it + 10) * 16_666_667L, 0) }
        val total = (System.nanoTime() - start) / 1e6 / count
        println("compose %.2f ms: scope %.2f ms, dashboard %.2f ms".format(
            total, (composer.scopeNanos - scope0) / 1e6 / count, (composer.dashboardNanos - dash0) / 1e6 / count))
    }

    private companion object {
        val VISUAL = setOf(VideoPart.OSCILLOSCOPE, VideoPart.DASHBOARD)
    }
}
