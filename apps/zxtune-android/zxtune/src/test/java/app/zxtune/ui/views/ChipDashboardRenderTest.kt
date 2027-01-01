package app.zxtune.ui.views

import android.graphics.Bitmap
import android.graphics.Canvas
import android.view.View
import androidx.test.core.app.ApplicationProvider
import app.zxtune.playback.ChipGauges
import app.zxtune.playback.ChipState
import app.zxtune.playback.VoiceGauges
import app.zxtune.playback.VoicesLayout
import java.io.File
import kotlin.math.sin
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/**
 * Renders dashboards of different chips with synthetic state, to check layout and (optionally) to review images
 * stored in directory from ZXTUNE_SCREENSHOTS environment variable.
 */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(qualifiers = "w411dp-h915dp-xxhdpi")
class ChipDashboardRenderTest {

    private class Voice(
        val kind: Int,
        val fields: IntArray,
        val freq: Float = 0f,
        val level: Float = -12f,
        val flags: Int = 1 or 2 or 4,
        val text: String = ""
    )

    private fun makeData(voices: List<Voice>): ByteArray {
        val data = ByteArray(voices.size * VoiceGauges.SIZE)
        voices.forEachIndexed { idx, voice ->
            val offset = idx * VoiceGauges.SIZE
            for (col in 0 until VoiceGauges.COLUMNS) {
                fun put(gauge: Int, min: Int, max: Int) {
                    data[offset + (gauge * VoiceGauges.COLUMNS + col) * 2] = min.toByte()
                    data[offset + (gauge * VoiceGauges.COLUMNS + col) * 2 + 1] = max.toByte()
                }
                val level = (180 + 60 * sin(col / 9.0 + idx)).toInt().coerceIn(0, 255)
                put(VoiceGauges.WAVE, 100, 160)
                put(VoiceGauges.LEVEL, level - 10, level)
                val pitch = 100 + ((col / 16 + idx) % 5) * 12
                put(VoiceGauges.FREQUENCY, pitch, pitch)
            }
            val state = offset + VoiceGauges.GAUGES * VoiceGauges.COLUMNS * 2
            putFloat(data, state, voice.freq)
            putFloat(data, state + 4, voice.level)
            data[state + 8] = voice.flags.toByte()
            data[state + 9] = voice.kind.toByte()
            voice.fields.forEachIndexed { f, value -> data[state + 10 + f] = value.toByte() }
            voice.text.toByteArray().forEachIndexed { c, b -> data[state + 10 + VoiceGauges.FIELDS + c] = b }
        }
        return data
    }

    private fun putFloat(data: ByteArray, at: Int, value: Float) {
        val bits = value.toRawBits()
        for (idx in 0 until 4) {
            data[at + idx] = (bits shr (idx * 8)).toByte()
        }
    }

    private fun render(name: String, layout: String, voices: List<Voice>, width: Int = 1080, height: Int = 1700) {
        val view = SidDashboardView(ApplicationProvider.getApplicationContext())
        val parsed = VoicesLayout.parse(layout)
        view.setVoicesData(parsed, makeData(voices), voices.size, "Emulation description\nscope: statistics")
        render(name, view, width, height)
    }

    private fun render(name: String, view: View, width: Int, height: Int) {
        view.measure(
            View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
            View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY)
        )
        view.layout(0, 0, width, height)
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        // values are eased between frames
        repeat(12) {
            bitmap.eraseColor(0)
            view.draw(Canvas(bitmap))
        }
        // something is drawn
        var lit = 0
        for (y in 0 until height step 4) {
            for (x in 0 until width step 4) {
                if (bitmap.getPixel(x, y) and 0xffffff != 0) {
                    ++lit
                }
            }
        }
        assertTrue(name, lit > 1000)
        System.getenv("ZXTUNE_SCREENSHOTS")?.let { dir ->
            File(dir).mkdirs()
            File(dir, "$name.png").outputStream().use { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) }
        }
    }

    @Test
    fun megaDrive() = render(
        "megadrive",
        "audio\nSEGA PSG\t1\t2\t3\tNoise\nYM2612\tFM 1\tFM 2\tFM 3\tFM 4\tFM 5\tFM 6\tDAC",
        listOf(
            Voice(VoiceGauges.Kind.PSG_TONE, intArrayOf(0, 0xfe, 0, 3), 440.4f, 0f),
            Voice(VoiceGauges.Kind.PSG_TONE, intArrayOf(4, 0x7f, 0, 3), 880.8f, -8f),
            Voice(VoiceGauges.Kind.PSG_TONE, intArrayOf(15, 0, 0, 3), 109f, -96f, 2 or 4),
            Voice(VoiceGauges.Kind.PSG_NOISE, intArrayOf(2, 1, 0, 3), 6991f, -4f, 1 or 2 or 4 or 8),
        ) + (0 until 6).map {
            Voice(
                VoiceGauges.Kind.OPN_FM,
                intArrayOf(it + 1, 3, 200, 120, 255 - it * 30, 230, intArrayOf(8, 8, 8, 8, 10, 14, 14, 15)[it + 1], 3, 0, 0, 15, 4),
                220f * (it + 1),
                -10f
            )
        } + listOf(Voice(VoiceGauges.Kind.OPN_DAC, intArrayOf(1, 200), 0f, 0f, 1))
    )

    @Test
    fun opl3() = render(
        "opl3",
        "audio\nYMF262\t1\t2\t3\t4\t5\t6\t7\t8\t9\tBass Drum\tSnare Drum\tTom Tom\tCymbal\tHi-Hat",
        (0 until 4).map {
            Voice(VoiceGauges.Kind.OPL_4OP, intArrayOf(it, 5, 230, 150, 200, 255, 0, 1, 2, 6, 1, 3), 330f, -6f)
        } + (4 until 9).map {
            Voice(VoiceGauges.Kind.OPL_2OP, intArrayOf(it % 2, 2, 180, 240, it % 4, (it + 1) % 4, 1, 2, 4), 196f, -12f)
        } + (0 until 5).map {
            Voice(VoiceGauges.Kind.OPL_RHYTHM, intArrayOf(it, 200 - it * 30, 1, 1), 110f, -3f, if (it == 0) 7 else 1 or 4 or 8)
        }
    )

    // S-DSP voices in every envelope mode: ADSR stages, release, GAIN direct/exponential/bent, silent voice
    private fun spcVoices(): List<Voice> {
        // MVOL EVOL EFB EDL FLG ESA, FIR (low pass), DIR NON EON PMON KON KOFF ENDX
        val globals = intArrayOf(
            0x7f, 0x7f, 0x30, 0xd0, 0x40, 5, 0x1a, 0xc0,
            0x0c, 0x21, 0x2b, 0x2b, 0x13, 0xfe, 0xf3, 0xf9,
            0x3c, 0x20, 0x0f, 0x40, 0, 0, 0x88, 0
        )
        // envx, mode, adsr1, adsr2, gain, srcn, vol L, vol R, pitch, flags (echo, pmod, noise), voice flags
        val regs = arrayOf(
            intArrayOf(90, 3, 0xff, 0xea, 0, 0x12, 100, 90, 0x1000, 1, 1 or 4),
            intArrayOf(70, 2, 0x8a, 0x54, 0, 0x03, 64, -64, 0x0b50, 1, 1 or 4),
            intArrayOf(50, 1, 0x84, 0xa0, 0, 0x07, 127, 30, 0x2000, 1, 1 or 4),
            intArrayOf(30, 0, 0x8f, 0xe5, 0, 0x0a, 80, 80, 0x0800, 0, 4),
            intArrayOf(80, 4, 0x00, 0, 0x50, 0x21, 50, 50, 0x0fa0, 0, 1 or 4),
            intArrayOf(60, 4, 0x00, 0, 0xb2, 0x30, 40, 40, 0x1200, 4, 1 or 4 or 8),
            intArrayOf(100, 4, 0x00, 0, 0xef, 0x31, 90, 20, 0x0c00, 2, 1 or 4),
            intArrayOf(0, 0, 0x8f, 0xe0, 0, 0, 0, 0, 0, 0, 4),
        )
        // sample flags (info, loop, end, position), length, loop and position blocks
        val samples = arrayOf(
            intArrayOf(1 or 2 or 8, 154, 120, 130),
            intArrayOf(1 or 8, 250, 0xffff, 40),
            intArrayOf(1 or 2 or 8, 2, 1, 1),
            intArrayOf(1 or 2 or 4 or 8, 127, 124, 125),
            intArrayOf(1 or 2 or 8, 60, 20, 33),
            intArrayOf(1 or 2 or 8, 30, 0, 5),
            intArrayOf(1 or 2 or 8, 900, 300, 600),
            intArrayOf(0, 0, 0, 0),
        )
        return regs.indices.map { idx ->
            val r = regs[idx]
            val s = samples[idx]
            val fields = IntArray(18 + globals.size)
            intArrayOf(r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8] and 0xff, r[8] shr 8, r[9]).copyInto(fields)
            fields[11] = s[0]
            for ((at, value) in listOf(12 to s[1], 14 to s[2], 16 to s[3])) {
                fields[at] = value and 0xff
                fields[at + 1] = value shr 8
            }
            globals.copyInto(fields, 18)
            Voice(VoiceGauges.Kind.SPC_DSP, fields, 0f, if (r[0] == 0) -96f else -12f, r[10])
        }
    }

    private val spcLayout = "audio\nS-DSP\tVoice 1\tVoice 2\tVoice 3\tVoice 4\tVoice 5\tVoice 6\tVoice 7\tVoice 8"

    private fun renderSpc(name: String, width: Int, height: Int, inspect: Int = -1): SidDashboardView {
        val view = SidDashboardView(ApplicationProvider.getApplicationContext())
        view.setVoicesData(VoicesLayout.parse(spcLayout), makeData(spcVoices()), 8, "S-DSP 32kHz, snes_spc\nscope: 8/8 ch")
        view.openSpcInspector(inspect)
        render(name, view, width, height)
        if (inspect < 0) {
            val colW = width.toFloat() / view.spcColumns
            checkGrid(if (view.spcCompact) view.spcCompactGrid else view.spcVoiceGrid, colW)
            checkGrid(view.spcGlobalGrid, width.toFloat())
        }
        return view
    }

    // rows are too low for plots, so they're text only
    @Test
    fun snes() {
        val view = renderSpc("snes", 1080, 1700)
        assertEquals(1, view.spcColumns)
        assertTrue(view.spcCompact)
        val captions = visibleCaptions(view.spcCompactGrid)
        assertTrue(captions.toString(), captions.size >= 10)
    }

    @Test
    fun snesInspector() {
        renderSpc("snes-inspector", 1080, 1700, 1)
    }

    @Test
    @Config(qualifiers = "w675dp-h1507dp-256dpi")
    fun snesInspectorDevice() {
        renderSpc("snes-inspector-device", 1080, 1330, 5)
    }

    // tap on voice opens inspector, the next tap returns to all voices
    @Test
    @Config(qualifiers = "w675dp-h1507dp-256dpi")
    fun snesTap() {
        val view = renderSpc("snes-tap", 1080, 1330)
        fun tap(x: Float, y: Float) {
            for (action in intArrayOf(android.view.MotionEvent.ACTION_DOWN, android.view.MotionEvent.ACTION_UP)) {
                val event = android.view.MotionEvent.obtain(0L, 0L, action, x, y, 0)
                view.onTouchEvent(event)
                event.recycle()
            }
        }
        tap(500f, view.spcRowHeight * 2.5f)
        assertEquals(2, view.spcFocus)
        tap(500f, 100f)
        assertEquals(-1, view.spcFocus)
    }

    // the same geometry as user's phone, see sid2Device
    @Test
    @Config(qualifiers = "w675dp-h1507dp-256dpi")
    fun snesDevice() {
        val view = renderSpc("snes-device", 1080, 1330)
        assertEquals(1, view.spcColumns)
        assertFalse(view.spcCompact)
        val captions = visibleCaptions(view.spcVoiceGrid)
        assertTrue(captions.toString(), captions.containsAll(listOf("Sample", "Level", "Stage", "Note", "Vol L", "Vol R")))
    }

    @Test
    @Config(qualifiers = "w914dp-h411dp-xxhdpi")
    fun snesLandscape() {
        val view = renderSpc("snes-landscape", 2400, 1000)
        assertEquals(2, view.spcColumns)
        // rows are short, so cells are aside of panels
        assertTrue(view.spcCellsAside)
        val captions = visibleCaptions(view.spcVoiceGrid)
        assertTrue(captions.toString(), captions.containsAll(listOf("Sample", "Level", "Stage", "Note", "Rate")))
    }

    @Test
    fun snesFullscreen() {
        val view = renderSpc("snes-fullscreen", 1080, 2300)
        val captions = visibleCaptions(view.spcVoiceGrid)
        assertTrue(captions.toString(), captions.containsAll(listOf("Sample", "Level", "Stage", "Note", "Rate", "Vol L", "Vol R")))
    }

    @Test
    fun mt32Parts() = render(
        "mt32parts",
        "audio\nMT-32\tPart 1\tPart 2\tPart 3\tPart 4\tPart 5\tPart 6\tPart 7\tPart 8\tRhythm",
        (0 until 9).map {
            Voice(
                VoiceGauges.Kind.MT32_PART,
                intArrayOf(3, 60, 64, 67, 0, 0, 0, 0, 0, 6),
                261.6f,
                0f,
                1 or 2,
                listOf("Slap Bass 1", "Str Sect 1", "Trumpet 1", "Brs Sect 1", "Fantasy", "Pipe Org 1", "Harp 1",
                    "Choir", "Rhythm")[it]
            )
        }
    )

    @Test
    fun mt32Partials() = render(
        "mt32partials",
        "audio\n" + (0 until 4).joinToString("\n") { g ->
            "Partials ${g * 8 + 1}-${g * 8 + 8}\t" + (1..8).joinToString("\t") { "${g * 8 + it}" }
        },
        (0 until 32).map { Voice(VoiceGauges.Kind.MT32_PARTIAL, intArrayOf(it % 4, it % 9 + 1, 60 + it), 261.6f, 0f, 1 or 2) }
    )

    @Test
    fun nes() = render(
        "nes",
        "audio\nNintendo NES\tSquare 1\tSquare 2\tTriangle\tNoise\tDMC",
        listOf(
            Voice(VoiceGauges.Kind.NES_PULSE, intArrayOf(2, 12, 0, 0xfd, 0, 1, 1), 440f, -2f),
            Voice(VoiceGauges.Kind.NES_PULSE, intArrayOf(1, 7, 1, 0x7e, 1, 1, 0), 330f, -6f),
            Voice(VoiceGauges.Kind.NES_TRIANGLE, intArrayOf(1, 0x50, 1, 1), 110f, 0f),
            Voice(VoiceGauges.Kind.NES_NOISE, intArrayOf(9, 0, 4, 1), 0f, -4f, 1 or 4 or 8),
            Voice(VoiceGauges.Kind.NES_DMC, intArrayOf(64, 15, 1, 0), 0f, 0f, 0),
        )
    )

    // SID registers 0x00..0x18, oscillators 0x19..0x1b and envelopes 0x1c..0x1e
    private fun makeSidData(chips: Int, regs: IntArray): ByteArray {
        val data = ByteArray(chips * ChipGauges.SIZE)
        for (chip in 0 until chips) {
            val offset = chip * ChipGauges.SIZE
            for (col in 0 until ChipGauges.COLUMNS) {
                fun put(gauge: Int, min: Int, max: Int) {
                    data[offset + (gauge * ChipGauges.COLUMNS + col) * 2] = min.coerceIn(0, 255).toByte()
                    data[offset + (gauge * ChipGauges.COLUMNS + col) * 2 + 1] = max.coerceIn(0, 255).toByte()
                }
                // noise, pulse, triangle-like oscillators
                val noise = (col * 7919 + chip * 31) % 256
                put(ChipGauges.wave(0), noise, noise)
                val pulse = if ((col / 20) % 3 == 0) 255 else 0
                put(ChipGauges.wave(1), pulse, pulse)
                val tri = (col * 8) % 512
                put(ChipGauges.wave(2), if (tri < 256) tri else 511 - tri, if (tri < 256) tri else 511 - tri)
                for (voice in 0 until 3) {
                    val env = (240 - (col + voice * 40) % 80 * 3).coerceAtLeast(0)
                    put(ChipGauges.envelope(voice), env - 5, env)
                    val pitch = 120 + ((col / 24 + voice) % 4) * 15
                    put(ChipGauges.frequency(voice), pitch, pitch)
                }
                put(ChipGauges.VOLUME, 255, 255)
                put(ChipGauges.RESONANCE, 170, 170)
                val cutoff = 40 + (col % 64)
                put(ChipGauges.CUTOFF, cutoff - 2, cutoff)
            }
            // last envelope column is rising for voice 2 to show attack phase
            data[offset + (ChipGauges.envelope(1) * ChipGauges.COLUMNS + 255) * 2] = 100
            data[offset + (ChipGauges.envelope(1) * ChipGauges.COLUMNS + 255) * 2 + 1] = 235.toByte()
            val state = offset + ChipGauges.GAUGES * ChipGauges.COLUMNS * 2
            regs.forEachIndexed { idx, value -> data[state + idx] = value.toByte() }
        }
        return data
    }

    private val sidRegs = intArrayOf(
        // V1: noise C5 (0x22D0 at PAL), filtered, sustain 60%
        0xd0, 0x22, 0x00, 0x08, 0x81, 0x09, 0x9a,
        // V2: pulse 37% with sync, attack
        0x67, 0x11, 0xe8, 0x05, 0x43, 0x5a, 0xf4,
        // V3: saw+triangle released
        0xe7, 0x02, 0x00, 0x00, 0x30, 0x00, 0x09,
        // cutoff 519, resonance 10, routing V1+V3, low-pass, volume 15
        0x07, 0x40, 0xa5, 0x1f,
        // oscillators
        0x80, 0xff, 0x40,
        // envelopes
        0x99, 0xd0, 0x40
    )

    private fun sidStatus(chips: Int) = "PAL, MOS6581, reSIDfp, resample\n" +
        "PlaySID one-file format (PSID), 50 Hz VBI (PAL), $chips SID, song 1/1\n" +
        "scope: 3/3 ch, trigger 1024us, sync device\noutput: 48000Hz buffer=160ms sync=timestamp\n" +
        "render: 213% realtime\ngpu: 89.8 fps, frame 11.14 ms (max 18.0), draw 10.59 ms (max 17.6)"

    private fun renderSid(name: String, chips: Int, width: Int = 1080, height: Int = 1700): SidDashboardView {
        val view = SidDashboardView(ApplicationProvider.getApplicationContext())
        view.setGaugesData(makeSidData(chips, sidRegs), chips, sidStatus(chips))
        render(name, view, width, height)
        checkGrid(view.voiceGrid, width.toFloat() / chips)
        checkGrid(view.globalGrid, width.toFloat() / chips)
        return view
    }

    // cells never overlap and are inside of chip's column
    private fun checkGrid(grid: SidDashboardView.CellGrid, width: Float) {
        for (a in grid.specs.indices) {
            if (!grid.visible[a]) continue
            assertTrue(grid.left[a] >= 0f && grid.right[a] <= width && grid.left[a] < grid.right[a])
            for (b in a + 1 until grid.specs.size) {
                if (grid.visible[b] && grid.line[a] == grid.line[b]) {
                    assertTrue("$a $b", grid.right[a] <= grid.left[b])
                }
            }
        }
    }

    private fun visibleCaptions(grid: SidDashboardView.CellGrid) = grid.specs.indices.filter { grid.visible[it] }.map { grid.specs[it].caption }

    @Test
    fun sid() {
        val view = renderSid("sidcells-single", 1)
        assertTrue(visibleCaptions(view.voiceGrid).toString(), visibleCaptions(view.voiceGrid).size >= 7)
    }

    // tune description is in now playing information, diagnostics are kept
    @Test
    fun sidNowPlaying() {
        val full = renderSid("sidcells-fullscreen", 1)
        val view = SidDashboardView(ApplicationProvider.getApplicationContext()).apply {
            showInfo = false
            setGaugesData(makeSidData(1, sidRegs), 1, sidStatus(1))
        }
        render("sidcells-now-playing", view, 1080, 1700)
        assertEquals(6, full.displayedLines.size)
        assertEquals(listOf("scope:", "output:", "render:", "gpu:"), view.displayedLines.map { it.substringBefore(' ') })
        view.showStatistics = false
        render("sidcells-now-playing-nostats", view, 1080, 1700)
        assertEquals(emptyList<String>(), view.displayedLines)
    }

    @Test
    fun sidSmall() {
        val view = renderSid("sidcells-small", 1, 720, 1500)
        assertTrue(view.voiceGrid.lines > 0)
    }

    @Test
    fun sidTiny() {
        // no space for cells, gauges are still drawn
        val view = renderSid("sidcells-tiny", 1, 480, 500)
        assertEquals(0, view.voiceGrid.lines)
    }

    @Test
    fun sid2() {
        val view = renderSid("sidcells-dual", 2)
        // the most important cells are kept
        val captions = visibleCaptions(view.voiceGrid)
        assertTrue(captions.toString(), captions.containsAll(listOf("Wave", "Note", "Level", "Stage")))
    }

    // the same geometry as user's phone: 1080px wide, ~1.6 scaled pixels per sp, dashboard below oscilloscope
    @Test
    @Config(qualifiers = "w675dp-h1507dp-256dpi")
    fun sid2Device() {
        val view = renderSid("sidcells-dual-device", 2, 1080, 1330)
        checkSingleLine(view)
        val captions = visibleCaptions(view.voiceGrid)
        assertTrue(captions.toString(), captions.containsAll(listOf("Wave", "Filter", "Release")))
    }

    @Test
    @Config(qualifiers = "w675dp-h1507dp-256dpi")
    fun sidDevice() {
        val view = renderSid("sidcells-single-device", 1, 1080, 1330)
        assertEquals(SidCells.VOICE.size, visibleCaptions(view.voiceGrid).size)
    }

    // cells repeated by gauges titles are dropped to keep voice on one line, no unique ones
    private fun checkSingleLine(view: SidDashboardView) {
        val grid = view.voiceGrid
        assertEquals(1, grid.lines)
        assertTrue(grid.scale >= 0.8f)
        for (idx in grid.specs.indices) {
            assertTrue(grid.specs[idx].caption, grid.visible[idx] || grid.specs[idx].inTitle)
        }
    }

    // 6.8" 1272px wide phone (e.g. OnePlus 15) at default and larger font sizes
    @Test
    @Config(qualifiers = "w424dp-h924dp-480dpi")
    fun sidNarrowDevice() {
        val view = renderSid("sidcells-narrow-device", 1, 1272, 2400)
        checkSingleLine(view)
        val captions = visibleCaptions(view.voiceGrid)
        assertTrue(captions.toString(), captions.containsAll(listOf("Wave", "Note", "Level")))
        for (fontScale in floatArrayOf(1.15f, 1.3f)) {
            org.robolectric.RuntimeEnvironment.setFontScale(fontScale)
            checkSingleLine(renderSid("sidcells-narrow-device-$fontScale", 1, 1272, 2400))
        }
    }

    @Test
    fun sidDescription() {
        val state = ChipState(sidRegs.map { it.toByte() }.toByteArray(), 0)
        val chip = SidDescription.Chip.fromStatus("PAL, MOS6581")
        assertEquals("Noise \u25CF", SidDescription.waveSummary(state, 0))
        assertEquals("Pulse 37% Sync \u25CF", SidDescription.waveSummary(state, 1))
        assertEquals("Saw+Tri", SidDescription.waveSummary(state, 2))
        assertEquals("60% Sus", SidDescription.envelopeSummary(state, 0, 0))
        assertEquals("81% Atk", SidDescription.envelopeSummary(state, 1, 1))
        assertEquals("25% Rel", SidDescription.envelopeSummary(state, 2, 0))
        assertEquals("C5 523Hz", SidDescription.frequencySummary(state, 0, chip))
        assertEquals("100%", SidDescription.volumeSummary(state))
        assertEquals("66%", SidDescription.resonanceSummary(state))
        assertEquals(SidDescription.NTSC_CLOCK, SidDescription.Chip.fromStatus("NTSC, MOS8580").clock)
        assertEquals("2ms", SidDescription.formatMs(SidDescription.attackMs(0)))
        assertEquals("24s", SidDescription.formatMs(SidDescription.decayMs(15)))
    }

    @Test
    fun sidCells() {
        val state = ChipState(sidRegs.map { it.toByte() }.toByteArray(), 0)
        val chip = SidDescription.Chip.fromStatus("PAL, MOS6581")
        fun voice(idx: Int, trend: Int) = SidVoiceText().apply { update(state, idx, trend, chip, 0) }.cells.let { cells ->
            SidCells.VOICE.indices.map { cells[it] }
        }
        assertEquals(
            listOf("Noise", "", "C5", "523 Hz", "\u2014", "Low", "60%", "Sustain", "2 ms", "750 ms", "60%", "1.5 s"),
            voice(0, 0)
        )
        assertEquals(
            listOf("Pulse", "37%", "C4", "262 Hz", "Sync V1", "\u2014", "81%", "Attack", "56 ms", "1.5 s", "100%", "114 ms"),
            voice(1, 1)
        )
        assertEquals(
            listOf("Saw+Tri", "", "F1", "44 Hz", "\u2014", "Low", "25%", "Release", "2 ms", "6 ms", "0%", "750 ms"),
            voice(2, 0)
        )
        val global = SidGlobalText().apply { update(state, chip) }.cells
        assertEquals(listOf("100%", "Low", "~440 Hz", "66%", "V1+V3"), SidCells.GLOBAL.indices.map { global[it] })
    }

    /**
     * Renders 60fps frames of jittering registers (vibrato, pulse width and cutoff sweeps, decaying envelope,
     * hard restart) on two chips at phone geometry and stacks title bands and cells of the first voice and global
     * rows of sampled frames: cells should stay in place while values written at each tick are readable (refreshed
     * a few times per second, swept range of vibrato).
     */
    @Test
    @Config(qualifiers = "w675dp-h1507dp-256dpi")
    fun sidSequence() {
        val width = 1080
        val height = 1330
        val view = SidDashboardView(ApplicationProvider.getApplicationContext())
        view.measure(
            View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
            View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY)
        )
        view.layout(0, 0, width, height)
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        val regs = sidRegs.copyOf()
        val frames = ArrayList<Bitmap>()
        var geometry: List<Float>? = null
        val pitches = HashSet<String>()
        val notes = HashSet<String>()
        val pulses = HashSet<String>()
        for (frame in 0 until 120) {
            val t = frame * 1000L / 60
            view.testFrameNanos = 1_000_000_000L + t * 1_000_000L
            jitter(regs, t)
            view.setGaugesData(makeSidData(2, regs), 2, sidStatus(2))
            bitmap.eraseColor(0)
            view.draw(Canvas(bitmap))
            val grid = view.voiceGrid
            val current = grid.left.toList() + grid.right.toList() + grid.line.map { it.toFloat() } + grid.scale
            if (geometry == null) {
                geometry = current
            } else {
                assertEquals("frame $frame", geometry, current)
            }
            val texts = view.voiceTexts[0][0]
            pitches.add(texts.cells[SidCells.PITCH])
            notes.add(texts.cells[SidCells.NOTE])
            pulses.add(view.voiceTexts[0][1].cells[SidCells.DUTY])
            if (frame % 12 == 0) {
                val rowH = view.gaugesRowHeight.toInt()
                val cellH = view.gaugesCellHeight.toInt()
                val band = minOf(TITLE_BAND, cellH)
                val strip = Bitmap.createBitmap(width, 2 * (band + rowH - cellH), Bitmap.Config.ARGB_8888)
                val canvas = Canvas(strip)
                var y = 0
                for (row in intArrayOf(0, 3)) {
                    val top = rowH * row
                    canvas.drawBitmap(
                        bitmap,
                        android.graphics.Rect(0, top, width, top + band),
                        android.graphics.Rect(0, y, width, y + band),
                        null
                    )
                    y += band
                    canvas.drawBitmap(
                        bitmap,
                        android.graphics.Rect(0, top + cellH, width, top + rowH),
                        android.graphics.Rect(0, y, width, y + rowH - cellH),
                        null
                    )
                    y += rowH - cellH
                }
                frames.add(strip)
            }
        }
        System.getenv("ZXTUNE_SCREENSHOTS")?.let { dir ->
            val gap = 6
            val strip = Bitmap.createBitmap(width, frames.sumOf { it.height + gap }, Bitmap.Config.ARGB_8888)
            val canvas = Canvas(strip)
            canvas.drawColor(android.graphics.Color.rgb(40, 0, 60))
            var y = 0
            for (frame in frames) {
                canvas.drawBitmap(frame, 0f, y.toFloat(), null)
                y += frame.height + gap
            }
            File(dir).mkdirs()
            File(dir, "sidcells-filmstrip.png").outputStream().use { strip.compress(Bitmap.CompressFormat.PNG, 100, it) }
        }
        // texts show exact value of each frame: vibrato is seen as changing pitch, never as range
        assertTrue(pitches.toString(), pitches.size > 4)
        assertTrue(pitches.toString(), pitches.none { it.contains('…') })
        assertTrue(notes.toString(), "C5" in notes)
        assertTrue(pulses.toString(), pulses.size > 4)
    }

    // triangle with vibrato on V1 (+-70 cents), pulse width sweep and hard restarts on V2, release on V3, cutoff sweep
    private fun jitter(regs: IntArray, t: Long) {
        val sec = t / 1000.0
        val freq = (0x22D0 * Math.pow(2.0, 0.7 * sin(2 * Math.PI * 6 * sec) / 12)).toInt()
        regs[0] = freq and 0xff
        regs[1] = freq shr 8
        regs[4] = 0x11
        val pulse = (0x5e8 + 0x400 * sin(2 * Math.PI * 0.7 * sec)).toInt()
        regs[9] = pulse and 0xff
        regs[10] = pulse shr 8
        regs[11] = if (t % 500 < 20) 0x42 else 0x43
        regs[0x1d] = (0xd0 + 40 * sin(2 * Math.PI * 1.5 * sec)).toInt()
        regs[0x1e] = (0x40 - (sec * 20).toInt()).coerceAtLeast(0)
        val cutoff = (519 + 300 * sin(2 * Math.PI * 0.4 * sec)).toInt()
        regs[0x15] = cutoff and 7
        regs[0x16] = cutoff shr 3
    }

    private companion object {
        const val TITLE_BAND = 70
    }
}
