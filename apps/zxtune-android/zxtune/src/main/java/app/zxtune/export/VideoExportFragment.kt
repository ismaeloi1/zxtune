/**
 * @file
 * @brief Video export options dialog
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.export

import android.app.Dialog
import android.net.Uri
import android.os.Bundle
import android.text.InputType
import android.view.View
import android.view.ViewGroup
import android.widget.AdapterView
import android.widget.ArrayAdapter
import android.widget.CheckBox
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.Spinner
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.core.view.isVisible
import androidx.fragment.app.DialogFragment
import androidx.fragment.app.FragmentActivity
import app.zxtune.R
import app.zxtune.ui.utils.FragmentParcelableProperty
import app.zxtune.ui.views.ScopePanelLayout

class VideoExportFragment : DialogFragment() {

    private var source by FragmentParcelableProperty.of<Uri>()
    private val title
        get() = arguments?.getString(ARG_TITLE).orEmpty()

    private lateinit var settings: VideoExportSettings
    private var panelWidth = 0
    private var panelHeight = 0
    private var showDashboard = true

    private val createDocument = registerForActivityResult(ActivityResultContracts.CreateDocument("video/*")) { uri ->
        uri?.let {
            VideoExportService.start(requireContext(), source, it, panelWidth, panelHeight, showDashboard)
            Toast.makeText(requireContext(), R.string.video_export_started, Toast.LENGTH_SHORT).show()
        }
        dismiss()
    }

    override fun onCreateDialog(savedInstanceState: Bundle?): Dialog {
        val ctx = requireContext()
        val prefs = ctx.getSharedPreferences(VideoExportService.PREFS, android.content.Context.MODE_PRIVATE)
        settings = VideoExportSettings.load(prefs)
        measurePanel()
        val content = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            val pad = (resources.displayMetrics.density * 20).toInt()
            setPadding(pad, pad / 2, pad, 0)
        }
        val sizeView = TextView(ctx)
        val custom = EditText(ctx).apply {
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
            setText(settings.customParameters)
            hint = VideoExportSettings.DEFAULT_CUSTOM
        }
        fun updateInfo() {
            val visual = VideoPart.OSCILLOSCOPE in settings.parts || VideoPart.DASHBOARD in settings.parts
            val composerHeight = (if (visual) panelHeight else 0) + footerEstimate()
            sizeView.text = getString(R.string.video_export_size, panelWidth and 7.inv(), maxOf(composerHeight, 64) and 7.inv())
            custom.isVisible = settings.preset == EncoderPreset.CUSTOM
        }
        content.addSpinner(
            R.string.video_export_container,
            JniVideoExport.Container.entries.map { "${it.name.lowercase().replaceFirstChar(Char::uppercase)} (.${it.extension})" },
            settings.container.ordinal,
        ) { settings = settings.copy(container = JniVideoExport.Container.entries[it]) }
        content.addSpinner(
            R.string.video_export_preset,
            resources.getStringArray(R.array.video_export_presets).toList(),
            settings.preset.ordinal,
        ) {
            settings = settings.copy(preset = EncoderPreset.entries[it])
            updateInfo()
        }
        content.addView(custom)
        content.addSpinner(
            R.string.video_export_fps,
            VideoExportSettings.FRAME_RATES.map { getString(R.string.video_export_fps_value, it) },
            VideoExportSettings.FRAME_RATES.indexOf(settings.fps),
        ) { settings = settings.copy(fps = VideoExportSettings.FRAME_RATES[it]) }
        content.addView(TextView(ctx).apply {
            setText(R.string.video_export_parts)
            setPadding(0, (resources.displayMetrics.density * 8).toInt(), 0, 0)
        })
        val labels = resources.getStringArray(R.array.video_export_parts)
        VideoPart.entries.forEach { part ->
            content.addView(CheckBox(ctx).apply {
                text = labels[part.ordinal]
                isChecked = part in settings.parts
                setOnCheckedChangeListener { _, checked ->
                    settings = settings.copy(parts = if (checked) settings.parts + part else settings.parts - part)
                    updateInfo()
                }
            })
        }
        content.addSpinner(
            R.string.video_export_audio,
            VideoExportSettings.AUDIO_BITRATES.map { getString(R.string.video_export_audio_value, it / 1000) },
            VideoExportSettings.AUDIO_BITRATES.indexOf(settings.audioBitrate),
        ) { settings = settings.copy(audioBitrate = VideoExportSettings.AUDIO_BITRATES[it]) }
        content.addView(sizeView)
        updateInfo()
        return AlertDialog.Builder(ctx)
            .setTitle(R.string.video_export_title)
            .setView(content)
            .setNegativeButton(android.R.string.cancel, null)
            .setPositiveButton(R.string.video_export_start, null)
            .create()
            .apply {
                setOnShowListener {
                    getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
                        if (settings.parts.isEmpty()) {
                            Toast.makeText(ctx, R.string.video_export_nothing, Toast.LENGTH_SHORT).show()
                            return@setOnClickListener
                        }
                        settings = settings.copy(customParameters = custom.text.toString().trim())
                        settings.save(prefs)
                        val name = title.ifEmpty { "zxtune" }.replace(Regex("[\\\\/:*?\"<>|]"), "_")
                        createDocument.launch("$name.${settings.container.extension}")
                    }
                }
            }
    }

    // canvas of now playing screen: video has the same layout as the user sees
    private fun measurePanel() {
        val activity = requireActivity()
        val panel = activity.findViewById<ScopePanelLayout?>(R.id.oscilloscope_panel)?.takeIf {
            it.isShown && it.width > 0 && it.height > 0
        }
        val metrics = resources.displayMetrics
        if (panel != null) {
            panelWidth = panel.width - panel.paddingLeft - panel.paddingRight
            panelHeight = panel.height - panel.paddingTop - panel.paddingBottom
            showDashboard = panel.getChildAt(1)?.visibility == View.VISIBLE
        } else {
            panelWidth = minOf(metrics.widthPixels, metrics.heightPixels)
            panelHeight = panelWidth * 5 / 4
        }
    }

    // as composed, see FrameComposer
    private fun footerEstimate(): Int {
        val parts = settings.parts
        if (parts.none { it.isFooter }) {
            return 0
        }
        var dp = 24
        if (VideoPart.TITLE in parts) dp += 30
        if (VideoPart.AUTHOR in parts) dp += 21
        if (VideoPart.DETAILS in parts) dp += 2 * 18
        if (VideoPart.PROGRESS in parts) dp += 40
        return (resources.displayMetrics.density * dp).toInt()
    }

    private fun ViewGroup.addSpinner(label: Int, items: List<String>, selected: Int, onSelected: (Int) -> Unit) {
        addView(TextView(context).apply {
            setText(label)
            setPadding(0, (resources.displayMetrics.density * 8).toInt(), 0, 0)
        })
        addView(Spinner(context).apply {
            adapter = ArrayAdapter(context, android.R.layout.simple_spinner_dropdown_item, items)
            setSelection(selected.coerceAtLeast(0))
            onItemSelectedListener = object : AdapterView.OnItemSelectedListener {
                override fun onItemSelected(parent: AdapterView<*>?, view: View?, position: Int, id: Long) = onSelected(position)

                override fun onNothingSelected(parent: AdapterView<*>?) = Unit
            }
        })
    }

    companion object {
        private const val ARG_TITLE = "title"

        fun show(activity: FragmentActivity, uri: Uri, title: String) {
            if (!JniVideoExport.isAvailable) {
                Toast.makeText(activity, R.string.video_export_unsupported, Toast.LENGTH_LONG).show()
                return
            }
            VideoExportFragment().apply {
                this.source = uri
                (arguments ?: Bundle().also { arguments = it }).putString(ARG_TITLE, title)
            }.show(activity.supportFragmentManager, null)
        }
    }
}
