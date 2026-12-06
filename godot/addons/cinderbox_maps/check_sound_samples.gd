extends SceneTree
## Checks an item's sounds as the game plays them (step 6b, M305): the package reader reads the WAV, and
## Godot is given its samples, never the file (no WAV parser of Godot's sees a mod's bytes).
##
##   godot --headless --path godot --script res://addons/cinderbox_maps/check_sound_samples.gd
##
## A WAV of each kind the reader takes (16-bit, 8-bit, 24-bit PCM, 32-bit float; mono and stereo)
## becomes a stream of the right rate, channels and length, its samples the file's: 16 bits as they
## are, 8 bits made signed, 24 bits and float made 16. One the reader refuses (ADPCM, a lie about its
## size) is no stream. Exit code 1 if any of it does not hold.

var _failures := 0


func _check(ok: bool, what: String) -> void:
	print("  %-60s %s" % [what, "ok" if ok else "FAIL"])
	if not ok:
		_failures += 1


## A WAV file: its format, channels, rate, bits, and its data's bytes.
func _wav(format: int, channels: int, rate: int, bits: int, data: PackedByteArray) -> PackedByteArray:
	var out := PackedByteArray()
	var block := channels * bits / 8
	out.append_array("RIFF".to_ascii_buffer())
	out.append_array(_u32(36 + data.size()))
	out.append_array("WAVEfmt ".to_ascii_buffer())
	out.append_array(_u32(16))
	out.append_array(_u16(format))
	out.append_array(_u16(channels))
	out.append_array(_u32(rate))
	out.append_array(_u32(rate * block))
	out.append_array(_u16(block))
	out.append_array(_u16(bits))
	out.append_array("data".to_ascii_buffer())
	out.append_array(_u32(data.size()))
	out.append_array(data)
	return out


func _u16(v: int) -> PackedByteArray:
	return PackedByteArray([v & 0xFF, (v >> 8) & 0xFF])


func _u32(v: int) -> PackedByteArray:
	return PackedByteArray([v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF, (v >> 24) & 0xFF])


## A sample of a 16-bit stream's data.
func _s16(data: PackedByteArray, i: int) -> int:
	var v := data[i * 2] | (data[i * 2 + 1] << 8)
	return v - 65536 if v >= 32768 else v


func _initialize() -> void:
	# 16 bits, mono, 22050 Hz: 100 samples of a ramp.
	var pcm16 := PackedByteArray()
	for i in 100:
		pcm16.append_array(_u16((i * 300 - 15000) & 0xFFFF))
	var s16: AudioStreamWAV = CbPackageFile.sound_of_wav(_wav(1, 1, 22050, 16, pcm16))
	_check(s16 != null and s16.format == AudioStreamWAV.FORMAT_16_BITS and s16.mix_rate == 22050 and not s16.stereo
		and s16.data == pcm16, "16 bits: its samples as they are")
	# 8 bits, stereo: unsigned in the file, signed for Godot.
	var pcm8 := PackedByteArray([0, 128, 255, 64])
	var s8: AudioStreamWAV = CbPackageFile.sound_of_wav(_wav(1, 2, 8000, 8, pcm8))
	_check(s8 != null and s8.format == AudioStreamWAV.FORMAT_8_BITS and s8.stereo and s8.mix_rate == 8000
		and s8.data == PackedByteArray([128, 0, 127, 192]), "8 bits: made signed, stereo kept")
	# 24 bits: the top two bytes of each sample.
	var pcm24 := PackedByteArray([0x11, 0x34, 0x12, 0xFF, 0xFF, 0x80])
	var s24: AudioStreamWAV = CbPackageFile.sound_of_wav(_wav(1, 1, 44100, 24, pcm24))
	_check(s24 != null and s24.format == AudioStreamWAV.FORMAT_16_BITS and s24.data.size() == 4
		and _s16(s24.data, 0) == 0x1234 and _s16(s24.data, 1) == -32513, "24 bits: made 16")
	# 32-bit float: clamped, made 16.
	var pcmf := PackedByteArray()
	for f in [0.5, -1.0, 2.0, 0.0]:
		var b := PackedByteArray()
		b.resize(4)
		b.encode_float(0, f)
		pcmf.append_array(b)
	var sf: AudioStreamWAV = CbPackageFile.sound_of_wav(_wav(3, 1, 48000, 32, pcmf))
	_check(sf != null and sf.data.size() == 8 and _s16(sf.data, 0) == 16384 and _s16(sf.data, 1) == -32767 and _s16(sf.data, 2) == 32767
		and _s16(sf.data, 3) == 0, "32-bit float: clamped, made 16")
	_check(s16 != null and is_equal_approx(s16.get_length(), 100.0 / 22050.0), "... and as long as the file says")
	# Refused by the reader: no stream.
	_check(CbPackageFile.sound_of_wav(_wav(0x11, 1, 22050, 4, pcm16)) == null, "ADPCM: refused, no stream")
	var lie := _wav(1, 1, 22050, 16, pcm16)
	lie.encode_u32(40, 999999)
	_check(CbPackageFile.sound_of_wav(lie) == null, "a data size past the file: refused")
	print("check_sound_samples: %s" % ("ok" if _failures == 0 else "%d FAILED" % _failures))
	quit(0 if _failures == 0 else 1)
