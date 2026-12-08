## PNG pictures to XBC7 (07.12.2026), the pack's own format (bridge/src/xeno_core.cpp, ReadPicture): a 32-byte header
## (magic "XBC7", 0, width, height, 0, 0, raw size, flags: bit 0 zlib) and the zlib of BC7 level 0. A picture so kept
## goes into the video memory compressed, a quarter of RGBA8's bytes: the ground's charts (tools/ground_whole.py) are
## large, and a 4 GB card does not hold many maps' charts as PNG.
##
##   Godot --headless --path game_work --script ../tools/to_xbc7.gd -- <folder or .png> ...
##
## Each <name>.png gets <name>.bc7 beside it (one already there and newer is kept); the PNG stays (the caller removes
## it). A line per folder; the exit code is the number of pictures that failed.
##
## --mips (08.12.2026, the world map's ground charts, tools/world_ground.py: seen far off, they need their smaller
## copies): the whole mipmap chain as Godot makes it, flags bit 1 set and the header's word 4 the levels; the bridge
## (xeno_core.cpp) loads such a file with its mipmaps, any other at level 0 as before.
extends SceneTree

var mips := false


func _convert(path: String) -> bool:
	var out := path.get_basename() + ".bc7"
	if FileAccess.file_exists(out) and FileAccess.get_modified_time(out) >= FileAccess.get_modified_time(path):
		return true
	var image := Image.load_from_file(path)
	if image == null or image.is_empty():
		return false
	image.convert(Image.FORMAT_RGBA8)
	var width := image.get_width()
	var height := image.get_height()
	if mips:
		image.generate_mipmaps()
	if image.compress(Image.COMPRESS_BPTC, Image.COMPRESS_SOURCE_GENERIC) != OK or image.get_format() != Image.FORMAT_BPTC_RGBA:
		return false
	@warning_ignore("integer_division")
	var level := ((width + 3) / 4) * ((height + 3) / 4) * 16
	var raw := image.get_data() if mips else image.get_data().slice(0, level)
	if raw.size() < level:
		return false
	var header := PackedByteArray()
	header.resize(32)
	header.fill(0)
	header[0] = 0x58
	header[1] = 0x42
	header[2] = 0x43
	header[3] = 0x37
	header.encode_u32(8, width)
	header.encode_u32(12, height)
	header.encode_u32(16, image.get_mipmap_count() + 1 if mips else 0)
	header.encode_u32(24, raw.size())
	header.encode_u32(28, 3 if mips else 1)
	var file := FileAccess.open(out + ".part", FileAccess.WRITE)
	if file == null:
		return false
	file.store_buffer(header)
	file.store_buffer(raw.compress(FileAccess.COMPRESSION_DEFLATE))
	file.close()
	return DirAccess.rename_absolute(out + ".part", out) == OK


func _init() -> void:
	var failed := 0
	for target in OS.get_cmdline_user_args():
		if target == "--mips":
			mips = true
			continue
		var paths: Array[String] = []
		if DirAccess.dir_exists_absolute(target):
			for name in DirAccess.get_files_at(target):
				if name.to_lower().ends_with(".png"):
					paths.append(target.path_join(name))
		else:
			paths.append(target)
		var started := Time.get_ticks_msec()
		var bad := 0
		for path in paths:
			if not _convert(path):
				bad += 1
				printerr("to_xbc7: FAILED ", path)
		failed += bad
		print("to_xbc7: %s: %d pictures, %d failed, %.1f s" % [target, paths.size(), bad, (Time.get_ticks_msec() - started) / 1000.0])
	quit(mini(failed, 255))
