package app.zxtune.ui.views

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import app.zxtune.playback.VoiceGauges
import app.zxtune.playback.VoiceGauges.Trk
import java.io.File
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.log10
import kotlin.math.roundToInt
import kotlin.math.sin
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/**
 * Paula channels of ProTracker module: registers and pattern views
 */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(qualifiers = "w411dp-h915dp-xxhdpi")
class AmigaDashboardRenderTest {

    private class Row(val note: Int, val ins: Int, val fx: Char?, val param: Int)

    private fun voice(
        data: ByteArray,
        idx: Int,
        period: Int,
        note: Int,
        sample: Int,
        name: String,
        volume: Int,
        flags: Int,
        length: Int,
        loop: IntRange?,
        position: Int,
        row: Int,
        rows: List<Row>,
        peaks: (Int) -> Int,
    ) {
        val state = idx * VoiceGauges.SIZE + VoiceGauges.GAUGES * VoiceGauges.COLUMNS * 2
        fun putFloat(at: Int, v: Float) {
            val bits = v.toRawBits()
            for (b in 0 until 4) data[at + b] = (bits shr (b * 8)).toByte()
        }

        val playing = flags and Trk.F_PLAYING != 0
        putFloat(state, if (playing) 3546895f / period else 0f)
        putFloat(state + 4, if (playing && volume > 0) 20 * log10(volume / 64f) else -96f)
        data[state + 8] = (if (playing) 1 or 2 or 4 else 0).toByte()
        data[state + 9] = VoiceGauges.Kind.TRACKER_CHANNEL.toByte()
        val f = state + 10
        fun put32(at: Int, v: Int) {
            for (b in 0 until 4) data[f + at + b] = (v shr (b * 8)).toByte()
        }
        data[f + Trk.FLAGS] = flags.toByte()
        data[f + Trk.VOLUME] = volume.toByte()
        data[f + Trk.PERIOD] = (period and 0xff).toByte()
        data[f + Trk.PERIOD + 1] = (period shr 8).toByte()
        data[f + Trk.PAN] = (if (idx == 0 || idx == 3) -64 else 64).toByte()
        data[f + Trk.SAMPLE] = sample.toByte()
        data[f + Trk.NOTE] = note.toByte()
        put32(Trk.LENGTH, length)
        put32(Trk.LOOP_START, loop?.first ?: 0)
        put32(Trk.LOOP_END, loop?.last ?: 0)
        put32(Trk.POSITION, position)
        data[f + Trk.LEVEL] = (volume * 255 / 64).toByte()
        data[f + Trk.SPEED] = 6
        data[f + Trk.ROW] = row.toByte()
        data[f + Trk.INSTRUMENT] = sample.toByte()
        data[f + Trk.ENGINE] = ((Trk.E_OPENMPT shl 4) or Trk.M_A500).toByte()
        for (r in 0 until Trk.ROWS_COUNT) {
            val cell = rows.getOrNull(r) ?: Row(0, 0, null, 0)
            data[f + Trk.ROWS + r * 4] = cell.note.toByte()
            data[f + Trk.ROWS + r * 4 + 1] = cell.ins.toByte()
            data[f + Trk.ROWS + r * 4 + 2] = (cell.fx?.code ?: 0).toByte()
            data[f + Trk.ROWS + r * 4 + 3] = cell.param.toByte()
        }
        for (p in 0 until Trk.PEAKS_COUNT) data[f + Trk.PEAKS + p] = peaks(p).coerceIn(0, 255).toByte()
        val text = name.toByteArray(Charsets.ISO_8859_1)
        for (c in 0 until VoiceGauges.TEXT) data[f + VoiceGauges.FIELDS + c] = text.getOrElse(c) { 0 }
    }

    // pattern of 4 channels: bass, lead with arpeggio, drums, pad with volume slide
    private fun pattern(row: Int, ch: Int): Row = when (ch) {
        0 -> if (row % 4 == 0) Row(intArrayOf(61, 61, 56, 59)[row / 16 % 4], 1, null, 0) else Row(0, 0, null, 0)

        1 -> if (row % 2 == 0) Row(intArrayOf(73, 76, 80, 83)[row / 2 % 4], 2, '0', 0x37) else Row(0, 0, 'A', 0x02)

        2 -> if (row % 8 == 4) Row(61, 3, null, 0) else Row(0, 0, null, 0)

        else -> if (row % 16 == 0) {
            Row(68, 4, 'C', 0x30)
        } else if (row % 16 == 8) {
            Row(0, 0, '4', 0x46)
        } else {
            Row(0, 0, null, 0)
        }
    }

    private fun fill(data: ByteArray, row: Int, frame: Int) {
        val led = Trk.F_LED or Trk.F_PAULA
        val rows = { ch: Int -> (0 until Trk.ROWS_COUNT).map { pattern(row + it, ch) } }
        voice(data, 0, 428, 61, 1, "Square bass", 64, Trk.F_PLAYING or Trk.F_LOOPED or led, 64, 0..64, frame * 7 % 64, row, rows(0)) { 200 }
        voice(data, 1, 214, 73, 2, "Saw lead", 48, Trk.F_PLAYING or Trk.F_LOOPED or led, 128, 0..128, frame * 13 % 128, row, rows(1)) {
            abs(240 - it * 32 % 480)
        }
        voice(
            data, 2, 428, 61, 3, "Snare noise", 64, (if (row % 8 >= 4) Trk.F_PLAYING else 0) or led, 3000, null,
            (frame * 97) % 3000, row, rows(2),
        ) { 242 - it * 16 }
        voice(data, 3, 285, 68, 4, "Sine pad", 40, Trk.F_PLAYING or Trk.F_LOOPED or led, 64, 0..64, frame * 5 % 64, row, rows(3)) {
            (110 + 110 * sin(2 * PI * it / 7.5)).roundToInt()
        }
    }

    private fun render(view: AmigaDashboard.View, file: String): Bitmap {
        val data = ByteArray(4 * VoiceGauges.SIZE)
        val w = 1080
        val h = 1300
        val bitmap = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        val density = 2.625f
        val dashboard = AmigaDashboard(density, 16 * density).also { it.view = view }
        // rows are played one by one, so history of pattern is collected
        for (frame in 0 until 120) {
            fill(data, frame / 6, frame)
            canvas.drawColor(Color.BLACK)
            dashboard.draw(canvas, data, 4, w.toFloat(), h.toFloat(), true)
        }
        System.getenv("ZXTUNE_SCREENSHOTS")?.let { dir ->
            File(dir).mkdirs()
            File(dir, file).outputStream().use { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) }
        }
        return bitmap
    }

    private fun lit(bitmap: Bitmap, x0: Int, y0: Int, x1: Int, y1: Int): Int {
        var result = 0
        for (y in y0 until y1) for (x in x0 until x1) if (Color.red(bitmap.getPixel(x, y)) > 200) ++result
        return result
    }

    @Test
    fun paulaRegisters() {
        val bitmap = render(AmigaDashboard.View.PAULA, "amiga-paula.png")
        // sample overview and texts of the first channel
        assertTrue(lit(bitmap, 0, 0, 1080, 300) > 500)
    }

    @Test
    fun trackerPattern() {
        val bitmap = render(AmigaDashboard.View.TRACKER, "amiga-pattern.png")
        // rows above and below the current one
        assertTrue(lit(bitmap, 0, 300, 1080, 1250) > 1000)
    }

    @Test
    fun notes() {
        // OpenMPT numbering, ProTracker notation for Paula modules
        assertEquals("C-2", AmigaDashboard.noteName(61, true))
        assertEquals("C-5", AmigaDashboard.noteName(61, false))
        assertEquals("—", AmigaDashboard.noteName(0, true))
        assertEquals("C-2 01 A0F", AmigaDashboard.cellText(61, 1, 'A'.code, 0x0F, true))
        assertEquals("··· ·· ···", AmigaDashboard.cellText(0, 0, 0, 0, true))
        assertEquals("^^^ ·· ···", AmigaDashboard.cellText(254, 0, 0, 0, true))
    }
}
