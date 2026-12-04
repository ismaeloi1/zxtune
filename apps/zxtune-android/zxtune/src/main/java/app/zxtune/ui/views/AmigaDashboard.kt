/**
 * @file
 * @brief Amiga Paula and tracker modules dashboard
 */
package app.zxtune.ui.views

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import app.zxtune.playback.VoiceGauges
import app.zxtune.playback.VoiceGauges.Trk
import app.zxtune.preferences.Preferences
import kotlin.math.abs
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Channels of tracker modules (libopenmpt and libxmp replayers). For Amiga formats they are the four DMA channels
 * of Paula (AUD0..AUD3: AUD0 and AUD3 on the left, AUD1 and AUD2 on the right).
 *
 * Two views, switched by tap:
 * - [View.PAULA]: per channel registers as programmed by replayer (AUDxLEN, AUDxPER, AUDxVOL), sample overview with
 *   its loop and the position being played, Amiga output filters state;
 * - [View.TRACKER]: pattern as in tracker, rows played so far scroll up, the current row is highlighted, the next
 *   ones are below.
 */
internal class AmigaDashboard(private val density: Float, private val textSize: Float) {

    enum class View { PAULA, TRACKER }

    var view = View.PAULA

    private val framePaint = Paint().apply {
        color = Color.argb(90, 255, 255, 255)
        style = Paint.Style.STROKE
        strokeWidth = density
    }
    private val gridPaint = Paint().apply {
        color = Color.argb(40, 255, 255, 255)
        strokeWidth = density
    }
    private val samplePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.argb(150, 255, 255, 255)
    }
    private val loopPaint = Paint().apply {
        color = Color.argb(45, 0, 229, 255)
    }
    private val headPaint = Paint().apply {
        color = Color.rgb(255, 196, 0)
        strokeWidth = density * 1.5f
    }
    private val levelPaint = Paint().apply {
        color = Color.rgb(0, 229, 255)
    }
    private val ledOnPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.rgb(255, 64, 64)
    }
    private val ledOffPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.argb(70, 255, 64, 64)
    }
    private val currentRowPaint = Paint().apply {
        color = Color.argb(60, 0, 229, 255)
    }
    private val titlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE
        textSize = this@AmigaDashboard.textSize
    }
    private val captionPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.argb(150, 255, 255, 255)
    }
    private val valuePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE
    }
    private val dimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.argb(110, 255, 255, 255)
    }
    private val monoPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE
        typeface = Typeface.MONOSPACE
    }
    private val monoDimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.argb(110, 255, 255, 255)
        typeface = Typeface.MONOSPACE
    }
    private val path = Path()
    private val rect = RectF()

    /**
     * @param paula voices are Paula channels (ProTracker notation of notes: period 428 is C-2)
     */
    fun draw(canvas: Canvas, data: ByteArray, voices: Int, width: Float, height: Float, paula: Boolean) {
        val channels = min(voices, MAX_CHANNELS)
        if (channels == 0) {
            return
        }
        history.update(data, channels)
        // too many channels for registers rows
        if (view == View.TRACKER || channels > MAX_PAULA_ROWS) {
            drawTracker(canvas, data, channels, width, height, paula)
        } else {
            drawPaula(canvas, data, channels, width, height, paula)
        }
    }

    // Registers view

    private fun drawPaula(canvas: Canvas, data: ByteArray, channels: Int, width: Float, height: Float, paula: Boolean) {
        // global row is lower: one line of cells
        val rowH = height / (channels + 0.6f)
        val lineH = rowH * LINE_PART
        captionPaint.textSize = min(textSize * 0.62f, lineH * 0.3f)
        valuePaint.textSize = min(textSize * 0.95f, lineH * 0.42f)
        dimPaint.textSize = valuePaint.textSize
        titlePaint.textSize = min(textSize, rowH * 0.22f)
        val sampleW = min(rowH * 2.4f, width * 0.36f)
        val barsW = density * 30
        val rightLeft = sampleW + barsW
        val rightW = width - rightLeft
        for (ch in 0 until channels) {
            val g = VoiceGauges(data, ch * VoiceGauges.SIZE)
            val top = rowH * ch
            drawSamplePanel(canvas, g, ch, 0f, top, sampleW, rowH, paula)
            drawBars(canvas, g, sampleW, top, barsW, rowH)
            drawValues(canvas, g, rightLeft, top, rightW, lineH, paula)
            drawSampleLine(canvas, g, rightLeft, top + lineH, rightW, rowH - lineH * 2)
            drawRegisters(canvas, g, ch, rightLeft, top + rowH - lineH, rightW, lineH, paula)
            canvas.drawLine(0f, top + rowH, width, top + rowH, gridPaint)
        }
        drawGlobal(canvas, VoiceGauges(data, 0), data, channels, 0f, rowH * channels, width, height - rowH * channels)
    }

    // Whole sample overview: loop area, position being played
    private fun drawSamplePanel(canvas: Canvas, g: VoiceGauges, ch: Int, left: Float, top: Float, w: Float, h: Float, paula: Boolean) {
        val pad = density * 4
        val flags = g.field(Trk.FLAGS)
        val playing = flags and Trk.F_PLAYING != 0
        val titleBase = top + pad - titlePaint.ascent()
        val title = channelName(ch, paula) + when {
            flags and Trk.F_MUTED != 0 -> " muted"
            !playing -> " off"
            else -> " ●"
        }
        canvas.drawText(title, left + pad, titleBase, if (playing) titlePaint else dimPaint)
        if (paula) {
            // stereo side of hardware channel
            val side = if (ch % 4 == 0 || ch % 4 == 3) "L" else "R"
            canvas.drawText(side, left + w - pad - dimPaint.measureText(side), titleBase, dimPaint)
        }
        rect.set(left + pad, titleBase + titlePaint.descent() + density * 2, left + w - pad, top + h - pad)
        canvas.drawRect(rect, framePaint)
        val length = g.field32(Trk.LENGTH)
        if (g.field(Trk.SAMPLE) == 0) {
            return
        }
        val midY = rect.centerY()
        val half = rect.height() / 2
        if (length > 0 && flags and Trk.F_LOOPED != 0) {
            val loopStart = g.field32(Trk.LOOP_START).coerceIn(0, length)
            val loopEnd = g.field32(Trk.LOOP_END).coerceIn(loopStart, length)
            canvas.drawRect(
                rect.left + rect.width() * loopStart / length,
                rect.top,
                rect.left + rect.width() * loopEnd / length,
                rect.bottom,
                loopPaint,
            )
        }
        val step = rect.width() / Trk.PEAKS_COUNT
        samplePaint.alpha = if (playing) 170 else 80
        for (idx in 0 until Trk.PEAKS_COUNT) {
            val peak = g.field(Trk.PEAKS + idx) * half / 255f
            canvas.drawRect(rect.left + step * idx + density / 2, midY - peak, rect.left + step * (idx + 1) - density / 2, midY + peak, samplePaint)
        }
        canvas.drawLine(rect.left, midY, rect.right, midY, gridPaint)
        if (playing && length > 0) {
            val x = rect.left + rect.width() * g.field32(Trk.POSITION).coerceIn(0, length) / length
            canvas.drawLine(x, rect.top, x, rect.bottom, headPaint)
        }
    }

    // final level and volume register of channel
    private fun drawBars(canvas: Canvas, g: VoiceGauges, left: Float, top: Float, w: Float, h: Float) {
        val pad = density * 4
        val bottom = top + h - pad
        val barTop = top + pad + titlePaint.fontSpacing
        val barW = (w - density * 8) / 2
        val playing = g.field(Trk.FLAGS) and Trk.F_PLAYING != 0
        rect.set(left + density * 2, barTop, left + density * 2 + barW, bottom)
        canvas.drawRect(rect, framePaint)
        val level = if (playing) g.field(Trk.LEVEL) / 255f else 0f
        canvas.drawRect(rect.left, rect.bottom - rect.height() * level, rect.right, rect.bottom, levelPaint)
        rect.offset(barW + density * 3, 0f)
        canvas.drawRect(rect, framePaint)
        canvas.drawRect(rect.left, rect.bottom - rect.height() * g.field(Trk.VOLUME) / 64f, rect.right, rect.bottom, samplePaint)
    }

    // what is heard
    private fun drawValues(canvas: Canvas, g: VoiceGauges, left: Float, top: Float, w: Float, h: Float, paula: Boolean) {
        val flags = g.field(Trk.FLAGS)
        val playing = flags and Trk.F_PLAYING != 0
        val hz = if (playing && g.hasFrequency) g.frequency else 0f
        val pan = g.signedField(Trk.PAN)
        val cells = arrayOf(
            "Note" to if (playing) noteName(g.field(Trk.NOTE), paula) else "—",
            "Rate" to if (hz > 0f) hzText(hz) else "—",
            "Level" to if (playing && g.hasLevel) dbText(g.level) else "—",
            "Pan" to when {
                flags and Trk.F_SURROUND != 0 -> "Surround"
                abs(pan) < 4 -> "C"
                pan < 0 -> "L%d".format(-pan * 100 / 128)
                else -> "R%d".format(pan * 100 / 127)
            },
        )
        drawCellsLine(canvas, cells, left, top, w, h, playing)
    }

    // sample being played: number, name, loop
    private fun drawSampleLine(canvas: Canvas, g: VoiceGauges, left: Float, top: Float, w: Float, h: Float) {
        val sample = g.field(Trk.SAMPLE)
        val flags = g.field(Trk.FLAGS)
        val length = g.field32(Trk.LENGTH)
        val cells = arrayOf(
            "Sample" to if (sample != 0) "%02X %s".format(sample, g.text.trim()).trim() else "—",
            "Length" to if (sample != 0) "%d".format(length) else "—",
            "Loop" to if (sample != 0 && flags and Trk.F_LOOPED != 0) {
                "%d–%d".format(g.field32(Trk.LOOP_START), g.field32(Trk.LOOP_END))
            } else {
                "—"
            },
            "Format" to if (flags and Trk.F_16BIT != 0) "16 bit" else "8 bit",
        )
        drawCellsLine(canvas, cells, left, top + (h - lineHeight()) / 2, w, lineHeight(), flags and Trk.F_PLAYING != 0)
    }

    // Paula registers as programmed by replayer, other trackers: channel values
    private fun drawRegisters(canvas: Canvas, g: VoiceGauges, ch: Int, left: Float, top: Float, w: Float, h: Float, paula: Boolean) {
        val flags = g.field(Trk.FLAGS)
        val playing = flags and Trk.F_PLAYING != 0
        val period = g.field16(Trk.PERIOD)
        val words = if (flags and Trk.F_16BIT != 0) g.field32(Trk.LENGTH) else g.field32(Trk.LENGTH) / 2
        val effect = rowEffect(g, 0)
        val cells = if (paula) {
            arrayOf(
                "AUD${ch}PER" to if (playing && period != 0) "%d".format(period) else "—",
                "AUD${ch}VOL" to "%d".format(g.field(Trk.VOLUME)),
                "AUD${ch}LEN" to if (g.field(Trk.SAMPLE) != 0) "$%04X".format(words and 0xffff) else "—",
                "DMA" to if (playing) "on" else "off",
                "Effect" to effect,
            )
        } else {
            arrayOf(
                "Volume" to "%d".format(g.field(Trk.VOLUME)),
                "Period" to if (playing && period != 0) "%d".format(period) else "—",
                "Instrument" to g.field(Trk.INSTRUMENT).let { if (it != 0) "%02X".format(it) else "—" },
                "Effect" to effect,
            )
        }
        drawCellsLine(canvas, cells, left, top, w, h, playing)
    }

    private fun drawGlobal(canvas: Canvas, g: VoiceGauges, data: ByteArray, channels: Int, left: Float, top: Float, w: Float, h: Float) {
        val engine = g.field(Trk.ENGINE)
        // LED filter is the same for all channels (one of CIA-A outputs)
        var led = false
        for (ch in 0 until channels) {
            led = led || VoiceGauges(data, ch * VoiceGauges.SIZE).field(Trk.FLAGS) and Trk.F_LED != 0
        }
        val paulaEmulated = g.field(Trk.FLAGS) and Trk.F_PAULA != 0
        val cells = arrayOf(
            "Replayer" to engineName(engine),
            "Output" to if (paulaEmulated) modelName(engine and 15) else "Interpolated",
            "LED filter" to if (!paulaEmulated) {
                "—"
            } else if (led) {
                "on"
            } else {
                "off"
            },
            "Speed" to "%d".format(g.field(Trk.SPEED)),
            "Row" to "%02d".format(g.field(Trk.ROW)),
        )
        val lineTop = top + (h - lineHeight()) / 2
        drawCellsLine(canvas, cells, left + density * 16, lineTop, w - density * 16, lineHeight(), true)
        if (paulaEmulated) {
            canvas.drawCircle(left + density * 9, lineTop + lineHeight() / 2, density * 4, if (led) ledOnPaint else ledOffPaint)
        }
    }

    // Pattern view

    private fun drawTracker(canvas: Canvas, data: ByteArray, channels: Int, width: Float, height: Float, paula: Boolean) {
        val headerH = min(height * 0.18f, textSize * 2.6f)
        val labelW = textSize * 1.8f
        val colW = (width - labelW) / channels
        // cell is "C-2 01 A0F": 10 characters, condensed if needed
        monoPaint.textSize = min(textSize, colW / 6.2f)
        monoDimPaint.textSize = monoPaint.textSize
        captionPaint.textSize = min(textSize * 0.62f, headerH * 0.3f)
        valuePaint.textSize = min(textSize * 0.9f, headerH * 0.4f)
        dimPaint.textSize = valuePaint.textSize
        val lineH = monoPaint.fontSpacing * 1.05f
        // header: channel, note being played, level
        for (ch in 0 until channels) {
            val g = VoiceGauges(data, ch * VoiceGauges.SIZE)
            val x = labelW + colW * ch
            val playing = g.field(Trk.FLAGS) and Trk.F_PLAYING != 0
            val pad = density * 3
            val captionBase = pad - captionPaint.ascent()
            drawFit(canvas, channelName(ch, paula), x + pad, captionBase, colW - pad * 2, captionPaint)
            drawFit(
                canvas,
                if (playing) noteName(g.field(Trk.NOTE), paula) else "—",
                x + pad,
                captionBase + captionPaint.descent() - valuePaint.ascent(),
                colW - pad * 2,
                if (playing) valuePaint else dimPaint,
            )
            val level = if (playing) g.field(Trk.LEVEL) / 255f else 0f
            canvas.drawRect(x + pad, headerH - density * 5, x + pad + (colW - pad * 2) * level, headerH - density * 2, levelPaint)
            if (ch != 0) {
                canvas.drawLine(x, 0f, x, height, gridPaint)
            }
        }
        canvas.drawLine(0f, headerH, width, headerH, gridPaint)
        // current row above the next ones known by replayer, previous ones (remembered) fill the rest
        val rowsTop = headerH + density * 2
        val rowsCount = ((height - rowsTop) / lineH).toInt().coerceAtLeast(1)
        val currentIdx = (rowsCount - Trk.ROWS_COUNT).coerceAtLeast(0)
        val row = VoiceGauges(data, 0).field(Trk.ROW)
        rect.set(0f, rowsTop + lineH * currentIdx, width, rowsTop + lineH * (currentIdx + 1))
        canvas.drawRect(rect, currentRowPaint)
        for (line in 0 until rowsCount) {
            val offset = line - currentIdx
            val baseline = rowsTop + lineH * line - monoPaint.ascent()
            val number = row + offset
            if (offset < Trk.ROWS_COUNT && -offset <= history.size && number in 0..255) {
                // ProTracker numbers rows in decimal, others in hexadecimal
                val label = if (paula) "%02d".format(number) else "%02X".format(number and 0xff)
                drawFit(canvas, label, density * 3, baseline, labelW - density * 6, monoDimPaint)
            }
            for (ch in 0 until channels) {
                val cell = when {
                    offset >= 0 && offset < Trk.ROWS_COUNT -> {
                        val g = VoiceGauges(data, ch * VoiceGauges.SIZE)
                        val at = Trk.ROWS + offset * 4
                        cellText(g.field(at), g.field(at + 1), g.field(at + 2), g.field(at + 3), paula)
                    }

                    offset < 0 -> history.cell(-offset - 1, ch, paula)

                    else -> null
                } ?: continue
                drawFit(canvas, cell, labelW + colW * ch + density * 3, baseline, colW - density * 6, if (offset == 0) monoPaint else monoDimPaint)
            }
        }
    }

    /**
     * Rows played so far: rows data come with states, so the current one is stored when row is changed
     */
    private inner class History {
        private val rows = ArrayDeque<IntArray>()
        private var lastRow = -1
        private var current = IntArray(0)

        val size
            get() = rows.size

        fun update(data: ByteArray, channels: Int) {
            if (current.size != channels * 4) {
                // another tune
                rows.clear()
                lastRow = -1
                current = IntArray(channels * 4)
            }
            val row = VoiceGauges(data, 0).field(Trk.ROW)
            if (row != lastRow) {
                // the stored row is played
                if (lastRow >= 0) {
                    rows.addFirst(current.copyOf())
                    while (rows.size > MAX_HISTORY) {
                        rows.removeLast()
                    }
                }
                lastRow = row
            }
            for (ch in 0 until channels) {
                val g = VoiceGauges(data, ch * VoiceGauges.SIZE)
                for (idx in 0 until 4) {
                    current[ch * 4 + idx] = g.field(Trk.ROWS + idx)
                }
            }
        }

        fun cell(back: Int, ch: Int, paula: Boolean): String? {
            val cells = rows.getOrNull(back) ?: return null
            if (ch * 4 + 3 >= cells.size) {
                return null
            }
            return cellText(cells[ch * 4], cells[ch * 4 + 1], cells[ch * 4 + 2], cells[ch * 4 + 3], paula)
        }
    }

    private val history = History()

    private fun lineHeight() = captionPaint.fontSpacing + valuePaint.fontSpacing

    private fun drawCellsLine(canvas: Canvas, cells: Array<Pair<String, String>>, left: Float, top: Float, w: Float, h: Float, on: Boolean) {
        val cellW = w / cells.size
        val pad = density * 4
        val captionBase = top + density - captionPaint.ascent()
        val valueBase = captionBase + captionPaint.descent() - valuePaint.ascent()
        cells.forEachIndexed { idx, (caption, value) ->
            val x = left + cellW * idx + pad
            val avail = cellW - pad * 2
            drawFit(canvas, caption, x, captionBase, avail, captionPaint)
            drawFit(canvas, value, x, valueBase, avail, if (on) valuePaint else dimPaint)
            if (idx != 0) {
                canvas.drawLine(left + cellW * idx, top + pad, left + cellW * idx, top + h - pad, gridPaint)
            }
        }
    }

    // values are never cut: long ones are condensed
    private fun drawFit(canvas: Canvas, text: String, x: Float, y: Float, avail: Float, paint: Paint) {
        val width = paint.measureText(text)
        if (width <= avail || width <= 0f) {
            canvas.drawText(text, x, y, paint)
        } else {
            canvas.save()
            canvas.scale(avail / width, 1f, x, y)
            canvas.drawText(text, x, y, paint)
            canvas.restore()
        }
    }

    private fun rowEffect(g: VoiceGauges, line: Int): String {
        val at = Trk.ROWS + line * 4
        val letter = g.field(at + 2)
        return if (letter == 0) "—" else "%c%02X".format(letter.toChar(), g.field(at + 3))
    }

    companion object {
        const val MAX_CHANNELS = 32
        private const val MAX_PAULA_ROWS = 8
        private const val MAX_HISTORY = 64
        private const val LINE_PART = 0.32f

        private val NOTES = arrayOf("C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-")

        /** Key of preference, see res/xml/preferences.xml */
        const val VIEW_KEY = "ui.amiga.view"

        fun loadView(ctx: Context) = runCatching {
            if (Preferences.getDefaultSharedPreferences(ctx).getString(VIEW_KEY, "0") == "1") View.TRACKER else View.PAULA
        }.getOrDefault(View.PAULA)

        fun saveView(ctx: Context, view: View) {
            runCatching {
                Preferences.getDefaultSharedPreferences(ctx).edit().putString(VIEW_KEY, if (view == View.TRACKER) "1" else "0").apply()
            }
        }

        fun isTracker(data: ByteArray, voices: Int) = voices > 0 && VoiceGauges(data, 0).kind == VoiceGauges.Kind.TRACKER_CHANNEL

        /**
         * @param note 1..120, 1 is C-0 (OpenMPT numbering)
         * @param paula ProTracker notation: three octaves lower (period 428 is C-2)
         */
        fun noteName(note: Int, paula: Boolean): String {
            if (note !in 1..120) {
                return "—"
            }
            val octave = (note - 1) / 12 - if (paula) 3 else 0
            return if (octave < 0) "—" else NOTES[(note - 1) % 12] + octave
        }

        fun cellText(note: Int, instrument: Int, effect: Int, param: Int, paula: Boolean): String {
            val noteText = when (note) {
                0 -> "···"
                254 -> "^^^"
                255 -> "==="
                else -> noteName(note, paula).let { if (it.length == 3) it else "···" }
            }
            val ins = if (instrument != 0) "%02X".format(instrument and 0xff) else "··"
            val fx = if (effect != 0) "%c%02X".format(effect.toChar(), param) else "···"
            return "$noteText $ins $fx"
        }

        fun channelName(ch: Int, paula: Boolean) = if (paula) "AUD$ch" else "Ch ${ch + 1}"

        fun engineName(engine: Int) = when (engine shr 4) {
            Trk.E_XMP -> "libxmp"
            else -> "libopenmpt"
        }

        fun modelName(model: Int) = when (model) {
            Trk.M_A500 -> "Paula A500"
            Trk.M_A1200 -> "Paula A1200"
            Trk.M_UNFILTERED -> "Paula unfiltered"
            else -> "Paula"
        }

        private fun hzText(hz: Float) = if (hz >= 1000f) "%.2f kHz".format(hz / 1000f) else "%d Hz".format(hz.roundToInt())

        private fun dbText(db: Float) = if (db <= -90f) {
            "−∞ dB"
        } else {
            "%s dB".format(if (db >= -0.05f) "0" else "−%.1f".format(-db))
        }
    }
}
