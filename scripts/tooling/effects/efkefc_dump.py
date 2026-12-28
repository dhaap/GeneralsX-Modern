#!/usr/bin/env python3
# GeneralsX @feature dhaap 27/12/2026 ModernEffekseer: prints what is inside an Effekseer .efkefc file: its chunks
# and the editor data (the project as XML, stored in a compact zlib-packed form). Use it to check what the editor
# understood from a project written by make_effekseer_effects.py, or to read the settings of an effect made by hand.
#
#   python3 scripts/tooling/effects/efkefc_dump.py assets/generalsx-big/Data/Effekseer/gx_test_burst.efkefc
import struct
import sys
import zlib


def chunks(blob):
	if blob[:4] != b"EFKE":
		raise SystemExit("not an .efkefc file (no EFKE header)")
	pos = 8
	while pos + 8 <= len(blob):
		tag = blob[pos:pos + 4].decode("ascii", "replace")
		size = struct.unpack_from("<i", blob, pos + 4)[0]
		yield tag, blob[pos + 8:pos + 8 + size]
		pos += 8 + size


def editor_xml(data):
	raw = zlib.decompress(data)
	pos = 0

	def i16():
		nonlocal pos
		v = struct.unpack_from("<h", raw, pos)[0]
		pos += 2
		return v

	def table():
		nonlocal pos
		out = {}
		for _ in range(i16()):
			n = i16()
			text = raw[pos:pos + n].decode("utf-8")
			pos += n
			out[i16()] = text
		return out

	def flag():
		nonlocal pos
		v = struct.unpack_from("<i", raw, pos)[0] != 0	# the editor writes booleans as 32-bit
		pos += 4
		return v

	keys = table()
	values = table()
	lines = []

	def walk(depth):
		for _ in range(i16()):
			name = keys[i16()]
			value = values[i16()] if flag() else None
			pad = "  " * depth
			if flag():
				lines.append("%s<%s>%s" % (pad, name, value or ""))
				walk(depth + 1)
				lines.append("%s</%s>" % (pad, name))
			elif value is None:
				lines.append("%s<%s/>" % (pad, name))
			else:
				lines.append("%s<%s>%s</%s>" % (pad, name, value, name))

	walk(0)
	return "\n".join(lines)


def main():
	if len(sys.argv) != 2:
		raise SystemExit(__doc__ or "usage: efkefc_dump.py <file.efkefc>")
	blob = open(sys.argv[1], "rb").read()
	for tag, data in chunks(blob):
		print("chunk %s: %d bytes" % (tag, len(data)))
		if tag == "EDIT":
			print(editor_xml(data))
		elif tag == "BIN_":
			print("  runtime data, magic %r, version %d" % (data[:4], struct.unpack_from("<i", data, 4)[0]))


if __name__ == "__main__":
	main()
