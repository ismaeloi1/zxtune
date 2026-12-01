/**
 * @file
 * @brief Video export settings
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.export

import android.content.SharedPreferences
import androidx.core.content.edit

/**
 * SVT-AV1 4.3 presets measured on oscilloscope pictures of 4 tracks (SID, Mega Drive, SNES, AY), 1080x1344 at 60fps.
 * Presets 9+ lose screen content tools (palette, intra block copy): files are 3-4 times larger at the same quality,
 * so preset 8 is the fastest one. Screen content mode is forced: pictures are always synthetic.
 * Each step from preset 8 to 2 saves 20-30% of size and doubles or triples encoding time.
 */
enum class EncoderPreset(val parameters: String) {
    /** Best quality for the size: about 46-50 dB PSNR */
    QUALITY("preset=4:crf=32:scm=1:enable-tf=0:enable-restoration=0:tune=0"),

    /** Balanced speed and size */
    PERFORMANCE("preset=6:crf=34:scm=1:enable-tf=0:enable-restoration=0:tune=0"),

    /** Fastest preset that keeps screen content tools */
    SPEED("preset=8:crf=35:scm=1:enable-tf=0:enable-restoration=0:tune=0"),

    /** Slowest preset at lower quality (about 42-45 dB PSNR) */
    SMALLEST("preset=2:crf=45:scm=1:enable-tf=0:enable-restoration=0:tune=0"),

    /** User's SVT-AV1 parameters */
    CUSTOM(""),
}

/** Parts of picture, each one is shown in video if checked */
enum class VideoPart {
    OSCILLOSCOPE,
    DASHBOARD,
    TITLE,
    AUTHOR,
    DETAILS,
    PROGRESS,
    ;

    val isFooter
        get() = this >= TITLE

    companion object {
        val DEFAULT = setOf(OSCILLOSCOPE, DASHBOARD, TITLE, AUTHOR, PROGRESS)
    }
}

data class VideoExportSettings(
    val container: JniVideoExport.Container = JniVideoExport.Container.MATROSKA,
    val preset: EncoderPreset = EncoderPreset.PERFORMANCE,
    val customParameters: String = DEFAULT_CUSTOM,
    val fps: Int = 60,
    val parts: Set<VideoPart> = VideoPart.DEFAULT,
    val audioBitrate: Int = 192_000,
) {
    val encoderParameters
        get() = if (preset == EncoderPreset.CUSTOM) customParameters else preset.parameters

    fun save(prefs: SharedPreferences) = prefs.edit {
        putString(KEY_CONTAINER, container.name)
        putString(KEY_PRESET, preset.name)
        putString(KEY_CUSTOM, customParameters)
        putInt(KEY_FPS, fps)
        putStringSet(KEY_PARTS, parts.mapTo(HashSet()) { it.name })
        putInt(KEY_AUDIO_BITRATE, audioBitrate)
    }

    companion object {
        val FRAME_RATES = intArrayOf(24, 25, 30, 50, 60, 90, 120)
        val AUDIO_BITRATES = intArrayOf(96_000, 128_000, 160_000, 192_000, 256_000, 320_000)
        const val DEFAULT_CUSTOM = "preset=6:crf=34:scm=1"

        private const val PREFIX = "ui.export."
        private const val KEY_CONTAINER = PREFIX + "container"
        private const val KEY_PRESET = PREFIX + "preset"
        private const val KEY_CUSTOM = PREFIX + "custom"
        private const val KEY_FPS = PREFIX + "fps"
        private const val KEY_PARTS = PREFIX + "parts"
        private const val KEY_AUDIO_BITRATE = PREFIX + "audio_bitrate"

        fun load(prefs: SharedPreferences) = VideoExportSettings(
            container = enumOf(prefs.getString(KEY_CONTAINER, null), JniVideoExport.Container.MATROSKA),
            preset = enumOf(prefs.getString(KEY_PRESET, null), EncoderPreset.PERFORMANCE),
            customParameters = prefs.getString(KEY_CUSTOM, null) ?: DEFAULT_CUSTOM,
            fps = prefs.getInt(KEY_FPS, 60).takeIf { it in FRAME_RATES } ?: 60,
            parts = prefs.getStringSet(KEY_PARTS, null)?.let { names ->
                VideoPart.entries.filterTo(HashSet()) { it.name in names }
            } ?: VideoPart.DEFAULT,
            audioBitrate = prefs.getInt(KEY_AUDIO_BITRATE, 192_000).takeIf { it in AUDIO_BITRATES } ?: 192_000,
        )

        private inline fun <reified T : Enum<T>> enumOf(name: String?, default: T) = enumValues<T>().firstOrNull { it.name == name } ?: default
    }
}
