dynamic_name := zxtune
dirs.root := ../../../../../..

source_dirs := .

libraries.common = analysis \
                   binary binary_compression binary_format_lite \
                   core core_plugins_archives_lite core_plugins_players \
                   devices_aym devices_beeper devices_dac devices_fm devices_saa devices_z80 \
                   formats_chiptune formats_packed formats_archived formats_archived_multitrack formats_multitrack \
                   module \
                   parameters \
                   sound strings \
                   tools

libraries.3rdparty = asap atrac9 ffmpeg FLAC gme he ht hvl lazyusf2 lhasa lzma mpg123 mt32emu ogg openmpt opus mgba sidplayfp snesspc sseqplayer unrar v2m vgm vgmstream vio2sf vorbis xmp z80ex zlib

# SVT-AV1 supports 64-bit architectures only
ifneq ($(filter arm64-v8a x86_64,$(arch)),)
libraries.common += media
libraries.3rdparty += svtav1
defines += ZXTUNE_VIDEO_EXPORT
endif

ld_flags += -Wl,--version-script=libzxtune.version

include $(dirs.root)/makefile.mak

install_$(platform):
	$(call copyfile_cmd,$(target),$(DESTDIR))

install_debug:
	$(call copyfile_cmd,$(target).pdb,$(DESTDIR))
