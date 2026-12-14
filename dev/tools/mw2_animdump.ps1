<#
mw2_animdump.ps1 -- copy a gun's view model animations out of MW2's own files.

MW2's SPAS pullout, idle, putaway and sprint clips, the rotations each joint
is stored with and the skeletons they play on are in the game's zone files
(zone\english\common_mp.ff and its neighbours), nowhere else. This finds them
in your own install and writes them, as the game stores them, into one small
text file. dev/tools/mw2_xanim.py reads that file (and reads a .ff directly):
every key of every joint, which side of a rotation each key is stored on, and
MW2's mix of any two clips.

Run it from any command prompt, the game running or not. Give this file's
whole path, so that the line works whatever folder the prompt is in:

  powershell -ExecutionPolicy Bypass -File "C:\Users\ZackI\Desktop\OneManIW\ProjectPeace\dev2\Peace\dev\tools\mw2_animdump.ps1"

(From the repository's own folder, -File dev\tools\mw2_animdump.ps1 is
enough. From anywhere else that short form stops with "The argument ... to
the -File parameter does not exist".)

It only reads the zone files; it changes nothing and sends nothing. The
report is saved to %TEMP%\mw2_animdump.txt (about a megabyte) and the file is
put on the clipboard: paste it into the chat, or attach it. It holds zone
file names and game data only: no path and nothing about your machine.

  -Game  "D:\Games\MW2"       the game's folder, if it is not found
  -Names viewmodel_spas12*    which assets, by name; * is any run of characters
                              and a name with none is the start of a name.
                              Letters match in either case. The default:
                              multiplayer's SPAS clips (viewmodel_spas12_hb*),
                              the rest of the SPAS (its aim clips, its
                              models), the view hands, the tactical USP's
                              clips (viewmodel_uspmgs*) and its gun
                              (viewmodel_metal_gear*), the plain USP, and the
                              Intervention (viewmodel_cheytac*).
                              The first is the one looked for in every zone
                              until it is found.

The report also lists, by name only, every view model animation and skeleton
the zones it read hold. It is the game's own data: attach it to the chat, do
not commit it.

The game is found from a running IW4x, then Steam's libraries, then the
programs Windows remembers running, then a look near the top of each drive.

Layouts are IW4x's (iw4x-client src/Game/Structs.hpp: XAnimParts, 88 bytes;
XModel, 304; src/Components/Modules/AssetInterfaces/IXAnimParts.cpp and
IXModel.cpp for the order the parts follow in). A zone file is 21 bytes of
header (version 276) and one zlib stream. In an unsigned zone (IWffu100:
single player's and IW4x's) the stream follows the header. A signed zone
(IWff0100: multiplayer's, common_mp.ff among them) is taken from there in
blocks of 0x2000 bytes, as MW2's own loader takes it (iw4x.exe 0x5B9870, and
0x5B96F0 for the first block): first the auth header, which starts IWffs100,
then groups of one block of 0x100 hashes and up to 0x100 blocks of the
stream. Nothing is encrypted. No hash and no signature is checked here: this
only reads your own files. A zone that cannot be read to its end gives one
line saying why and nothing else, and the next zone is read.

Everything but the last few lines is the C# below, which is also built and
run on its own (mono) against IW4x's public zone files, and against signed
zones made from them; see dev/MW2_VIEWMODEL_ANIM.md, "Reading MW2's
animations".
#>
param(
	[string]$Game = "",
	[string[]]$Names = @("viewmodel_spas12_hb*", "viewmodel_spas12*", "viewmodel_base_viewhands*",
		"viewmodel_uspmgs*", "viewmodel_metal_gear*", "viewmodel_usp*", "viewmodel_cheytac*"),
	[string]$Out = ""
)
$ErrorActionPreference = "Stop"

# C# 5 only: Windows PowerShell 5.1 compiles this with the .NET Framework's csc.
$source = @'
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Text;
using Microsoft.Win32;

public static class Mw2AnimDump
{
	public static int Window = 48 * 1024 * 1024;	// of the inflated zone held at once
	public static int Margin = 4 * 1024 * 1024;		// no asset copied here is longer
	const int Behind = 1024;				// kept before the scan point: an asset's struct lies before its name
	const uint Inline = 0xFFFFFFFF;			// a pointer whose data follows in the stream
	const int AnimSize = 88;				// XAnimParts
	const int ModelSize = 304;				// XModel
	const int Slack = 64;
	const int DeltaRoom = 65536;			// for an animation's delta part, which only the reader measures
	const int Context = 1024;				// copied around a name that is no asset's (a weapon's list of clips)
	const int ContextBefore = 160;
	const int BigContext = 16384;			// and around one that looks like an asset this does not know
	const int MaxContexts = 12;				// for each name asked for
	const int MaxBigContexts = 8;
	const int MinLiteral = 6;				// characters a name must have before its first *
	const string CatalogStart = "viewmodel_";	// every animation and skeleton named so is listed, by name
	const int Block = 0x2000;				// a signed zone is taken in blocks of this many bytes
	const int GroupBlocks = 0x100;			// blocks of its stream that follow each block of their hashes
	const string AuthStart = "IWffs100";	// what a signed zone's first block starts with

	static byte[] Buffer48;

	public static string Summary = "";

	// Why a zone could not be read. The reason alone is the zone's line in the log.
	sealed class ZoneError : Exception
	{
		public ZoneError(string reason) : base(reason) { }
	}

	// The zlib stream of a signed zone (IWff0100). After its 21 bytes of header MW2's loader
	// takes the file in blocks of 0x2000 bytes (iw4x.exe 0x5B9870): first the auth header, which
	// starts IWffs100 (0x5B96F0), then groups, each one block of 0x100 hashes followed by up to
	// 0x100 blocks of the stream. This reads from the first group on. The loader checks every
	// block against its hash and the auth header against a signature; nothing here does.
	sealed class SignedStream : Stream
	{
		readonly Stream file;
		readonly byte[] hashes = new byte[Block];
		int left;					// bytes of the stream's block being read that are still to hand over
		int blocks;					// blocks of the stream begun in this group
		public long Taken;			// bytes of the stream handed over
		public bool Starved;		// more was asked for than the file holds: its stream is cut short

		public SignedStream(Stream file) { this.file = file; }

		public override int Read(byte[] buffer, int offset, int count)
		{
			if (count <= 0) return 0;
			if (left == 0)
			{
				if (blocks == GroupBlocks) blocks = 0;
				if (blocks == 0 && Fill(file, hashes, 0, Block) < Block) { Starved = true; return 0; }
				blocks++;
				left = Block;
			}
			int n = file.Read(buffer, offset, Math.Min(count, left));
			if (n <= 0) { Starved = true; return 0; }
			left -= n;
			Taken += n;
			return n;
		}

		public override bool CanRead { get { return true; } }
		public override bool CanSeek { get { return false; } }
		public override bool CanWrite { get { return false; } }
		public override long Length { get { throw new NotSupportedException(); } }
		public override long Position
		{
			get { throw new NotSupportedException(); }
			set { throw new NotSupportedException(); }
		}
		public override void Flush() { }
		public override long Seek(long offset, SeekOrigin origin) { throw new NotSupportedException(); }
		public override void SetLength(long value) { throw new NotSupportedException(); }
		public override void Write(byte[] buffer, int offset, int count) { throw new NotSupportedException(); }
	}

	// Reads n bytes into b at o, or as many as there are. Returns how many.
	static int Fill(Stream s, byte[] b, int o, int n)
	{
		int got = 0;
		while (got < n)
		{
			int r = s.Read(b, o + got, n - got);
			if (r <= 0) break;
			got += r;
		}
		return got;
	}

	static string Hex(byte[] b, int o, int n)
	{
		StringBuilder sb = new StringBuilder();
		for (int i = 0; i < n; i++) sb.Append(i > 0 ? " " : "").Append(b[o + i].ToString("X2"));
		return sb.ToString();
	}

	// A message as one line.
	static string OneLine(string s)
	{
		return (s ?? "").Replace("\r", " ").Replace("\n", " ");
	}

	static uint U32(byte[] b, int o) { return BitConverter.ToUInt32(b, o); }
	static int U16(byte[] b, int o) { return BitConverter.ToUInt16(b, o); }

	static byte Lower(byte c) { return (c >= 65 && c <= 90) ? (byte)(c + 32) : c; }

	static bool Matches(byte[] b, int p, int end, byte[] needle)
	{
		if (p + needle.Length > end) return false;
		for (int i = 0; i < needle.Length; i++)
			if (Lower(b[p + i]) != needle[i]) return false;
		return true;
	}

	// The n characters at p against a lower case pattern in which * is any run of characters.
	static bool Glob(byte[] b, int p, int n, byte[] pattern)
	{
		int i = 0, k = 0, star = -1, mark = 0;
		while (i < n)
		{
			if (k < pattern.Length && pattern[k] == (byte)'*') { star = k++; mark = i; }
			else if (k < pattern.Length && pattern[k] == Lower(b[p + i])) { i++; k++; }
			else if (star >= 0) { k = star + 1; i = ++mark; }
			else return false;
		}
		while (k < pattern.Length && pattern[k] == (byte)'*') k++;
		return k == pattern.Length;
	}

	// The index of the 0 that ends the name at p, or -1 if what is there is not a name.
	static int NameEnd(byte[] b, int p, int end)
	{
		for (int i = p; i < end && i < p + 128; i++)
		{
			byte c = b[i];
			if (c == 0) return i > p ? i : -1;
			if (c < 33 || c > 126) return -1;
		}
		return -1;
	}

	static bool NullOrInline(byte[] b, int o)
	{
		uint v = U32(b, o);
		return v == 0 || v == Inline;
	}

	// The length in the stream of the XAnimParts whose struct is at s, or 0 if there is none
	// there. exact: the bytes that are the animation's own for certain.
	static int AnimLength(byte[] b, int s, int end, out int exact)
	{
		exact = 0;
		if (s < 0 || s + AnimSize > end) return 0;
		if (U32(b, s) != Inline) return 0;
		float fps = BitConverter.ToSingle(b, s + 0x28);
		if (!(fps > 0.0f && fps < 1000.0f)) return 0;
		for (int i = 0; i < 10; i++)
			if (!NullOrInline(b, s + 0x30 + 4 * i)) return 0;
		int z = NameEnd(b, s + AnimSize, end);
		if (z < 0) return 0;
		int frames = U16(b, s + 0xE);
		long n = AnimSize + (z - (s + AnimSize)) + 1;
		n += 2 * b[s + 0x1A];								// names
		n += 8 * b[s + 0x1B];								// notify
		n += U16(b, s + 4);									// dataByte
		n += 2 * U16(b, s + 6);								// dataShort
		n += 4 * U16(b, s + 8);								// dataInt
		n += 2 * (long)U32(b, s + 0x20);					// randomDataShort
		n += U16(b, s + 0xA);								// randomDataByte
		n += 4 * U16(b, s + 0xC);							// randomDataInt
		n += (long)U32(b, s + 0x24) * (frames > 255 ? 2 : 1);	// indices
		if (n > Margin - DeltaRoom - Slack) return 0;
		exact = (int)n;
		if (U32(b, s + 0x54) != 0) n += DeltaRoom;
		return (int)n + Slack;
	}

	// The length of an XModel's struct, name and skeleton, or 0 if there is none at s.
	static int ModelLength(byte[] b, int s, int end, out int exact)
	{
		exact = 0;
		if (s < 0 || s + ModelSize > end) return 0;
		if (U32(b, s) != Inline) return 0;
		int bones = b[s + 4], roots = b[s + 5];
		if (bones == 0 || roots == 0 || roots > bones) return 0;
		float scale = BitConverter.ToSingle(b, s + 8);
		if (!(scale > 0.001f && scale < 1000.0f)) return 0;
		if (U32(b, s + 36) != Inline) return 0;				// boneNames
		for (int o = 40; o <= 56; o += 4)					// parentList, quats, trans, partClassification, baseMat
			if (!NullOrInline(b, s + o)) return 0;
		int z = NameEnd(b, s + ModelSize, end);
		if (z < 0) return 0;
		int n = bones - roots;
		exact = ModelSize + (z - (s + ModelSize)) + 1 + 2 * bones + n + 8 * n + 12 * n + bones + 32 * bones;
		return exact + 256;
	}

	// A struct that is not an animation's or a model's as this knows them, but has one's first fields.
	static bool LooksLikeAsset(byte[] b, int p)
	{
		if (p >= AnimSize && U32(b, p - AnimSize) == Inline)
		{
			float fps = BitConverter.ToSingle(b, p - AnimSize + 0x28);
			if (fps > 0.0f && fps < 1000.0f) return true;
		}
		if (p >= ModelSize && U32(b, p - ModelSize) == Inline && b[p - ModelSize + 4] != 0)
		{
			float scale = BitConverter.ToSingle(b, p - ModelSize + 8);
			if (scale > 0.001f && scale < 1000.0f) return true;
		}
		return false;
	}

	static void WriteText(BinaryWriter w, string s)
	{
		byte[] t = Encoding.UTF8.GetBytes(s);
		if (t.Length > 65535) { byte[] cut = new byte[65535]; Buffer.BlockCopy(t, 0, cut, 0, cut.Length); t = cut; }
		w.Write((ushort)t.Length);
		w.Write(t);
	}

	static string Key(int kind, byte[] b, int s, int len)
	{
		uint h = 2166136261;
		for (int i = 0; i < len; i++) { h ^= b[s + i]; h *= 16777619; }
		return kind + ":" + len + ":" + h;
	}

	// The zone's script strings: joint and note names are numbers into this list.
	static List<byte[]> Strings(byte[] b, int len)
	{
		List<byte[]> list = new List<byte[]>();
		if (len < 0x38) return list;
		uint count = U32(b, 0x28);
		if (U32(b, 0x2C) != Inline || count > 200000) return list;
		long pos = 0x38 + 4L * count;
		if (pos > len) return list;
		for (int i = 0; i < count; i++)
		{
			if (U32(b, 0x38 + 4 * i) != Inline) { list.Add(new byte[0]); continue; }
			int e = (int)pos;
			while (e < len && b[e] != 0) e++;
			if (e >= len) break;
			int n = Math.Min(e - (int)pos, 65535);
			byte[] s = new byte[n];
			Buffer.BlockCopy(b, (int)pos, s, 0, n);
			list.Add(s);
			pos = e + 1;
		}
		return list;
	}

	// Scans one zone file. Adds to found[i] the animations copied for names[i], and to
	// skeletons[i] the skeletons.
	static void ScanZone(string path, int zoneIndex, byte[][] patterns, byte[][] needles, int[] found, int[] skeletons,
		BinaryWriter payload, Dictionary<string, bool> seen, Dictionary<string, int> catalog, StringBuilder log)
	{
		string file = Path.GetFileName(path);
		byte[] catalogStart = Encoding.ASCII.GetBytes(CatalogStart);
		int anims = 0, models = 0, mentions = 0;
		int[] contexts = new int[patterns.Length], bigContexts = new int[patterns.Length];
		using (FileStream fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite, 1 << 20))
		{
			byte[] head = new byte[23];
			int got = 0;
			while (got < head.Length)
			{
				int r = fs.Read(head, got, head.Length - got);
				if (r <= 0) break;
				got += r;
			}
			if (got < head.Length || head[0] != 'I' || head[1] != 'W' || head[2] != 'f' || head[3] != 'f')
			{
				log.AppendLine(file + ": not a zone file");
				return;
			}
			int version = BitConverter.ToInt32(head, 8);
			Stream packed = fs;				// the zone's zlib stream, after the two bytes it starts with
			SignedStream signed = null;
			if (version == 276 && head[21] != 0x78)
			{
				// A signed zone: its first block starts IWffs100 and its stream is in the blocks after it.
				byte[] auth = new byte[Block];
				auth[0] = head[21];
				auth[1] = head[22];
				int n = 2 + Fill(fs, auth, 2, Block - 2);
				if (n >= AuthStart.Length && Encoding.ASCII.GetString(auth, 0, AuthStart.Length) == AuthStart)
				{
					if (n < Block)
						throw new ZoneError("signed, but the file ends inside its first block, " + n + " bytes in");
					signed = new SignedStream(fs);
					byte[] first = new byte[16];
					n = Fill(signed, first, 0, 2);
					if (n < 2) throw new ZoneError("signed, but the file ends before its stream starts");
					if (first[0] != 0x78)
					{
						n += Fill(signed, first, 2, first.Length - 2);
						throw new ZoneError("signed, but its stream starts " + Hex(first, 0, n) + ", which is not how zlib's does");
					}
					packed = signed;
				}
			}
			if (signed == null && (version != 276 || head[21] != 0x78))
			{
				log.AppendLine(file + ": " + Encoding.ASCII.GetString(head, 0, 8) + " version " + version +
					", byte 21 is " + head[21].ToString("X2") + ": not read");
				return;
			}

			MemoryStream assets = new MemoryStream();
			BinaryWriter aw = new BinaryWriter(assets);
			List<byte[]> strings = null;
			StringBuilder names = new StringBuilder();
			long total = 0, contextEnd = -1;
			using (DeflateStream z = new DeflateStream(packed, CompressionMode.Decompress))
			{
				if (Buffer48 == null || Buffer48.Length != Window) Buffer48 = new byte[Window];
				byte[] buf = Buffer48;
				long start = 0;
				int len = 0, scan = 0;
				bool eof = false;
				while (true)
				{
					while (len < buf.Length)
					{
						int r;
						try { r = z.Read(buf, len, buf.Length - len); }
						catch (Exception ex)
						{
							// Where a signed zone's stream stops making sense is where its layout was misread:
							// block Taken / 0x2000 of the stream, at most a read's length too far.
							if (signed == null) throw;
							throw new ZoneError("signed, but its stream is damaged about " + signed.Taken + " bytes in (" +
								ex.GetType().Name + ": " + OneLine(ex.Message) + ")");
						}
						if (r <= 0) { eof = true; break; }
						len += r;
					}
					if (strings == null) strings = Strings(buf, len);
					int limit = eof ? len : len - Margin;
					for (int p = scan; p < limit; p++)
					{
						byte c = Lower(buf[p]);
						bool hit = false;
						for (int k = 0; k < needles.Length && !hit; k++)
							hit = c == needles[k][0] && Matches(buf, p, len, needles[k]);
						if (!hit) continue;
						int e = NameEnd(buf, p, len);
						if (e < 0) continue;

						// An asset whose name this is has its struct just before it.
						int exact, kind = 1, s = p - AnimSize;
						int n = AnimLength(buf, s, len, out exact);
						if (n == 0) { kind = 2; s = p - ModelSize; n = ModelLength(buf, s, len, out exact); }
						if (n == 0) kind = 0;
						if (kind != 0 && Matches(buf, p, len, catalogStart))
						{
							string listed = (kind == 1 ? "a" : "m") + Encoding.ASCII.GetString(buf, p, e - p);
							if (!catalog.ContainsKey(listed)) catalog[listed] = catalog.Count;
						}
						int which = -1;
						for (int k = 0; k < patterns.Length && which < 0; k++)
							if (Glob(buf, p, e - p, patterns[k])) which = k;
						if (which < 0) continue;

						if (kind == 0)
						{
							// Not an asset this knows. If a struct seems to start where an animation's or a
							// model's would, copy enough to read it by hand; otherwise a little of what is there.
							if (start + p < contextEnd) continue;
							if (LooksLikeAsset(buf, p) && bigContexts[which] < MaxBigContexts)
							{
								s = Math.Max(0, p - ModelSize); n = Math.Min(len - s, BigContext);
								bigContexts[which]++;
							}
							else
							{
								if (contexts[which] >= MaxContexts) continue;
								s = Math.Max(0, p - ContextBefore); n = Math.Min(len - s, Context);
								contexts[which]++;
							}
							contextEnd = start + s + n;
							exact = n;
						}
						if (s + n > len) n = len - s;
						if (exact > n) exact = n;
						string key = Key(kind, buf, s, exact);
						if (seen.ContainsKey(key)) continue;
						seen[key] = true;
						aw.Write((byte)'A');
						aw.Write((byte)kind);
						aw.Write((uint)zoneIndex);
						aw.Write((ulong)(start + s));
						aw.Write((uint)(p - s));
						aw.Write((uint)n);
						aw.Write(buf, s, n);
						if (kind == 0) { mentions++; continue; }
						names.Append("  ").Append(kind == 1 ? "animation " : "skeleton  ")
							.Append(Encoding.ASCII.GetString(buf, p, e - p)).Append("  ").Append(exact).AppendLine(" bytes");
						if (kind == 1) { anims++; found[which]++; } else { models++; skeletons[which]++; }
					}
					if (eof) { total = start + len; break; }
					int drop = limit - Behind;
					Buffer.BlockCopy(buf, drop, buf, 0, len - drop);
					start += drop;
					len -= drop;
					scan = Behind;
				}
			}
			if (signed != null && signed.Starved)
				throw new ZoneError("signed, but the file ends before its stream does, " + total + " bytes into the zone");
			log.AppendLine(file + ": " + total + " bytes, " + anims + " animations, " + models + " skeletons" +
				(mentions > 0 ? ", " + mentions + " other mentions" : ""));
			log.Append(names.ToString());
			if (assets.Length > 0)
			{
				payload.Write((byte)'Z');
				payload.Write((uint)zoneIndex);
				WriteText(payload, file);
				payload.Write((ulong)total);
				payload.Write((uint)strings.Count);
				for (int i = 0; i < strings.Count; i++)
				{
					payload.Write((ushort)strings[i].Length);
					payload.Write(strings[i]);
				}
				aw.Flush();
				payload.Write(assets.GetBuffer(), 0, (int)assets.Length);
			}
		}
	}

	// A name asked for, as the scan uses it: lower case, and the start of a name unless it has a *.
	static byte[] Pattern(string name)
	{
		string t = name.Trim().ToLowerInvariant();
		if (t.IndexOf('*') < 0) t += "*";
		return Encoding.ASCII.GetBytes(t);
	}

	// What is wrong with the names asked for, or null.
	public static string BadNames(string[] names)
	{
		if (names == null || names.Length == 0) return "No names were given.";
		for (int i = 0; i < names.Length; i++)
		{
			string t = names[i].Trim();
			int star = t.IndexOf('*');
			if ((star < 0 ? t.Length : star) < MinLiteral)
				return "\"" + names[i] + "\": a name needs at least " + MinLiteral + " characters before its first *.";
			for (int k = 0; k < t.Length; k++)
				if (t[k] < 33 || t[k] > 126) return "\"" + names[i] + "\": a name is plain characters with no spaces.";
		}
		return null;
	}

	// files: zone files, the likeliest first; the first `primary` of them are always read, the
	// rest only until the first name has given an animation. Returns the report.
	public static string Run(string[] files, string[] names, int primary)
	{
		byte[][] patterns = new byte[names.Length][];
		List<byte[]> starts = new List<byte[]>();
		starts.Add(Encoding.ASCII.GetBytes(CatalogStart));
		for (int i = 0; i < names.Length; i++)
		{
			patterns[i] = Pattern(names[i]);
			byte[] literal = new byte[Array.IndexOf(patterns[i], (byte)'*')];
			Buffer.BlockCopy(patterns[i], 0, literal, 0, literal.Length);
			bool covered = false;		// by a start that this one begins with
			for (int k = 0; k < starts.Count && !covered; k++)
				covered = starts[k].Length <= literal.Length && Matches(literal, 0, literal.Length, starts[k]);
			if (!covered) starts.Add(literal);
		}
		byte[][] needles = starts.ToArray();
		MemoryStream raw = new MemoryStream();
		BinaryWriter payload = new BinaryWriter(raw);
		Dictionary<string, bool> seen = new Dictionary<string, bool>();
		Dictionary<string, int> catalog = new Dictionary<string, int>();
		StringBuilder log = new StringBuilder();
		int[] found = new int[names.Length], skeletons = new int[names.Length];
		for (int i = 0; i < files.Length; i++)
		{
			if (i >= primary && found[0] > 0) break;
			Console.WriteLine("reading " + Path.GetFileName(files[i]) + " ...");

			// A zone that cannot be read to its end leaves one line and nothing else: what it gave
			// before it failed is not kept, counted or listed, so a later zone's copy of it still is.
			int[] foundBefore = (int[])found.Clone(), skeletonsBefore = (int[])skeletons.Clone();
			Dictionary<string, bool> seenBefore = new Dictionary<string, bool>(seen);
			Dictionary<string, int> catalogBefore = new Dictionary<string, int>(catalog);
			long payloadBefore = raw.Length;
			int logBefore = log.Length;
			try
			{
				ScanZone(files[i], i, patterns, needles, found, skeletons, payload, seen, catalog, log);
			}
			catch (Exception ex)
			{
				found = foundBefore;
				skeletons = skeletonsBefore;
				seen = seenBefore;
				catalog = catalogBefore;
				raw.SetLength(payloadBefore);
				log.Length = logBefore;
				log.AppendLine(Path.GetFileName(files[i]) + ": " + (ex is ZoneError ? ex.Message + ": not read" :
					ex.GetType().Name + ": " + OneLine(ex.Message)));
			}
		}
		int anims = 0;
		for (int i = 0; i < names.Length; i++)
		{
			anims += found[i];
			log.AppendLine(names[i] + ": " + found[i] + " animations, " + skeletons[i] + " skeletons");
		}

		// Every view model animation ("a") and skeleton ("m") the zones read hold, by name.
		string[] listed = new string[catalog.Count];
		foreach (KeyValuePair<string, int> entry in catalog) listed[entry.Value] = entry.Key;
		payload.Write((byte)'C');
		payload.Write((uint)listed.Length);
		for (int i = 0; i < listed.Length; i++) WriteText(payload, listed[i]);
		log.AppendLine(listed.Length + " view model animations and skeletons listed by name");

		payload.Write((byte)'N');
		WriteText(payload, log.ToString());
		payload.Write((byte)'E');
		payload.Flush();

		MemoryStream packed = new MemoryStream();
		using (DeflateStream d = new DeflateStream(packed, CompressionMode.Compress, true))
			d.Write(raw.GetBuffer(), 0, (int)raw.Length);
		StringBuilder sb = new StringBuilder();
		sb.Append("MW2ANIMDUMP 2 raw=").Append(raw.Length).Append(" packed=").Append(packed.Length)
			.Append(" animations=").Append(anims).Append("\n");
		string text = Convert.ToBase64String(packed.GetBuffer(), 0, (int)packed.Length);
		for (int i = 0; i < text.Length; i += 76)
			sb.Append(text, i, Math.Min(76, text.Length - i)).Append("\n");
		sb.Append("END\n");
		Summary = log.ToString();
		return sb.ToString();
	}

	// ---- finding the game ----

	static readonly string[] Exes = { "iw4x.exe", "iw4mp.exe", "iw4m.exe", "iw4sp.exe", "iw4x-sp.exe" };

	static bool HasZone(string dir)
	{
		try { return !string.IsNullOrEmpty(dir) && Directory.Exists(Path.Combine(dir, "zone")); }
		catch { return false; }
	}

	static bool IsGame(string dir)
	{
		if (!HasZone(dir)) return false;
		try
		{
			for (int i = 0; i < Exes.Length; i++)
				if (File.Exists(Path.Combine(dir, Exes[i]))) return true;
		}
		catch { }
		return false;
	}

	static string FromProcesses()
	{
		for (int i = 0; i < Exes.Length; i++)
		{
			try
			{
				Process[] list = Process.GetProcessesByName(Path.GetFileNameWithoutExtension(Exes[i]));
				for (int k = 0; k < list.Length; k++)
				{
					try
					{
						string dir = Path.GetDirectoryName(list[k].MainModule.FileName);
						if (HasZone(dir)) return dir;
					}
					catch { }
				}
			}
			catch { }
		}
		return null;
	}

	// Steam's libraryfolders.vdf: "path" "D:\\SteamLibrary" (older files: "1" "D:\\SteamLibrary").
	public static void LibraryFolders(string file, List<string> into)
	{
		string[] lines;
		try { lines = File.ReadAllLines(file); } catch { return; }
		for (int i = 0; i < lines.Length; i++)
		{
			string[] t = lines[i].Split('"');
			if (t.Length < 5 || t[0].Trim().Length != 0) continue;
			string key = t[1], value = t[3].Replace("\\\\", "\\");
			bool digits = key.Length > 0;
			for (int k = 0; k < key.Length; k++) if (key[k] < '0' || key[k] > '9') digits = false;
			if (string.Equals(key, "path", StringComparison.OrdinalIgnoreCase) || (digits && value.IndexOf(':') == 1))
				into.Add(value);
		}
	}

	static string FromSteam()
	{
		List<string> libs = new List<string>();
		string[] keys = { "HKEY_CURRENT_USER\\Software\\Valve\\Steam", "HKEY_LOCAL_MACHINE\\SOFTWARE\\WOW6432Node\\Valve\\Steam",
			"HKEY_LOCAL_MACHINE\\SOFTWARE\\Valve\\Steam" };
		string[] values = { "SteamPath", "InstallPath" };
		for (int i = 0; i < keys.Length; i++)
			for (int k = 0; k < values.Length; k++)
			{
				try
				{
					string v = Registry.GetValue(keys[i], values[k], null) as string;
					if (!string.IsNullOrEmpty(v)) libs.Add(v.Replace('/', '\\'));
				}
				catch { }
			}
		int roots = libs.Count;
		for (int i = 0; i < roots; i++)
		{
			try { LibraryFolders(Path.Combine(libs[i], "steamapps\\libraryfolders.vdf"), libs); } catch { }
		}
		for (int i = 0; i < libs.Count; i++)
		{
			try
			{
				string dir = Path.Combine(libs[i], "steamapps\\common\\Call of Duty Modern Warfare 2");
				if (HasZone(dir)) return dir;
			}
			catch { }
		}
		return null;
	}

	// The programs Windows remembers running: value names that are, or begin with, a program's path.
	static string FromRegistryNames()
	{
		string[] keys = { "Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\Shell\\MuiCache",
			"Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Compatibility Assistant\\Store" };
		for (int i = 0; i < keys.Length; i++)
		{
			try
			{
				using (RegistryKey key = Registry.CurrentUser.OpenSubKey(keys[i]))
				{
					if (key == null) continue;
					string[] names = key.GetValueNames();
					for (int k = 0; k < names.Length; k++)
					{
						string dir = ProgramFolder(names[k]);
						if (dir != null && HasZone(dir)) return dir;
					}
				}
			}
			catch { }
		}
		return null;
	}

	// "D:\Games\MW2\iw4x.exe.FriendlyAppName" -> "D:\Games\MW2", or null.
	public static string ProgramFolder(string name)
	{
		string lower = name.ToLowerInvariant();
		for (int i = 0; i < Exes.Length; i++)
		{
			int at = lower.IndexOf("\\" + Exes[i]);
			if (at > 0) return name.Substring(0, at);
		}
		return null;
	}

	// Breadth first, so a folder near the top is found before the whole drive has been walked.
	public static string SearchFolder(string root, int depth)
	{
		string[] skip = { "windows", "$recycle.bin", "system volume information", "programdata", "appdata",
			"node_modules", ".git", "$windows.~bt", "$windows.~ws", "recovery", "msocache" };
		Queue<KeyValuePair<string, int>> queue = new Queue<KeyValuePair<string, int>>();
		queue.Enqueue(new KeyValuePair<string, int>(root, 0));
		while (queue.Count > 0)
		{
			KeyValuePair<string, int> at = queue.Dequeue();
			DirectoryInfo[] subs;
			try { subs = new DirectoryInfo(at.Key).GetDirectories(); } catch { continue; }
			for (int i = 0; i < subs.Length; i++)
			{
				try
				{
					if ((subs[i].Attributes & FileAttributes.ReparsePoint) != 0) continue;
					string name = subs[i].Name.ToLowerInvariant();
					if (Array.IndexOf(skip, name) >= 0) continue;
					if (IsGame(subs[i].FullName)) return subs[i].FullName;
					if (at.Value + 1 < depth) queue.Enqueue(new KeyValuePair<string, int>(subs[i].FullName, at.Value + 1));
				}
				catch { }
			}
		}
		return null;
	}

	static string FromDrives()
	{
		DriveInfo[] drives;
		try { drives = DriveInfo.GetDrives(); } catch { return null; }
		for (int i = 0; i < drives.Length; i++)
		{
			try
			{
				if (!drives[i].IsReady) continue;
				if (drives[i].DriveType != DriveType.Fixed && drives[i].DriveType != DriveType.Removable) continue;
				Console.WriteLine("looking for the game on " + drives[i].Name + " ...");
				string dir = SearchFolder(drives[i].RootDirectory.FullName, 7);
				if (dir != null) return dir;
			}
			catch { }
		}
		return null;
	}

	public static string FindGame()
	{
		string dir = FromProcesses();
		if (dir == null) dir = FromSteam();
		if (dir == null) dir = FromRegistryNames();
		if (dir == null) dir = FromDrives();
		return dir;
	}

	// The game's zone files: the zones every multiplayer map loads first, then the rest, smallest first.
	public static string[] ZoneFiles(string game, out int primary)
	{
		string[] first = { "common_mp.ff", "patch_mp.ff", "code_post_gfx_mp.ff", "code_pre_gfx_mp.ff",
			"localized_common_mp.ff", "localized_code_post_gfx_mp.ff" };
		List<string> all = new List<string>();
		Collect(Path.Combine(game, "zone"), 0, all);
		List<string> files = new List<string>();
		for (int i = 0; i < first.Length; i++)
			for (int k = 0; k < all.Count; k++)
				if (string.Equals(Path.GetFileName(all[k]), first[i], StringComparison.OrdinalIgnoreCase)) files.Add(all[k]);
		primary = files.Count;
		List<KeyValuePair<long, string>> rest = new List<KeyValuePair<long, string>>();
		for (int k = 0; k < all.Count; k++)
		{
			if (files.Contains(all[k])) continue;
			long size = 0;
			try { size = new FileInfo(all[k]).Length; } catch { }
			rest.Add(new KeyValuePair<long, string>(size, all[k]));
		}
		rest.Sort(delegate(KeyValuePair<long, string> a, KeyValuePair<long, string> b)
		{
			int c = a.Key.CompareTo(b.Key);
			return c != 0 ? c : string.CompareOrdinal(a.Value, b.Value);
		});
		for (int k = 0; k < rest.Count; k++) files.Add(rest[k].Value);
		return files.ToArray();
	}

	static void Collect(string dir, int depth, List<string> into)
	{
		try
		{
			string[] files = Directory.GetFiles(dir, "*.ff");
			Array.Sort(files, StringComparer.OrdinalIgnoreCase);
			into.AddRange(files);
			if (depth >= 3) return;
			string[] subs = Directory.GetDirectories(dir);
			Array.Sort(subs, StringComparer.OrdinalIgnoreCase);
			for (int i = 0; i < subs.Length; i++) Collect(subs[i], depth + 1, into);
		}
		catch { }
	}

	// The whole job. Returns 0 when the report was written.
	public static int Dump(string game, string[] names, string outPath)
	{
		// powershell -File hands "-Names a,b" over as one string.
		List<string> split = new List<string>();
		for (int i = 0; names != null && i < names.Length; i++)
		{
			string[] parts = (names[i] ?? "").Split(',');
			for (int k = 0; k < parts.Length; k++)
				if (parts[k].Trim().Length > 0) split.Add(parts[k].Trim());
		}
		names = split.ToArray();
		if (string.IsNullOrEmpty(game))
		{
			game = FindGame();
			if (game == null)
			{
				Console.WriteLine("The game was not found. Run the same line again with its folder, the one that holds the zone folder, added:");
				Console.WriteLine("  -Game \"D:\\path\\to\\Modern Warfare 2\"");
				return 1;
			}
		}
		else if (!HasZone(game))
		{
			Console.WriteLine("There is no zone folder in " + game + ". Give the folder that holds iw4x.exe or iw4mp.exe.");
			return 1;
		}
		string bad = BadNames(names);
		if (bad != null)
		{
			Console.WriteLine(bad);
			return 1;
		}
		Console.WriteLine("game: " + game);
		int primary;
		string[] files = ZoneFiles(game, out primary);
		if (files.Length == 0)
		{
			Console.WriteLine("No .ff files under the zone folder of " + game + ".");
			return 1;
		}
		string report = Run(files, names, primary);
		File.WriteAllText(outPath, report, new ASCIIEncoding());
		Console.WriteLine();
		Console.WriteLine(Summary);
		return 0;
	}
}
'@
if (-not ([System.Management.Automation.PSTypeName]'Mw2AnimDump').Type) {
	Add-Type -TypeDefinition $source -Language CSharp
}

if (-not $Out) { $Out = Join-Path $env:TEMP "mw2_animdump.txt" }
$result = [Mw2AnimDump]::Dump($Game, [string[]]$Names, $Out)
if ($result -ne 0) { exit 1 }

$clip = ""
try { Set-Clipboard -LiteralPath $Out; $clip = " The file is on your clipboard: paste it into the chat." } catch { }
try { Start-Process explorer.exe -ArgumentList ('/select,"' + $Out + '"') } catch { }
Write-Host "Saved to $Out.$clip Or attach that file. Send it back to Claude."
