#!/usr/bin/env python3
"""Packs the text of a MOBI or AZW3 file again in HUFF/CDIC compression, which Calibre reads but does not write.

  python3 huffpack.py in.mobi out.mobi

The input must be compressed with PalmDOC (Calibre's default). The dictionary gets words that are packed themselves and
more entries than fit one CDIC record, and the codes are of up to 11 bits and more, so a reader's every path is used.
"""

import collections
import heapq
import struct
import sys

HUFFCDIC = 17480
CDIC_BITS = 9  # entries in a CDIC record: 2^9


def read_records(data):
    count = struct.unpack(">H", data[76:78])[0]
    starts = [struct.unpack(">I", data[78 + 8 * i : 82 + 8 * i])[0] for i in range(count)] + [len(data)]
    return [data[a:b] for a, b in zip(starts, starts[1:])]


def write_records(head, records):
    out = head[:76] + struct.pack(">H", len(records))
    at = len(out) + 8 * len(records) + 2
    for i, record in enumerate(records):
        out += struct.pack(">II", at, i)
        at += len(record)
    return out + b"\0\0" + b"".join(records)


def split_trailer(record, flags):
    """The record's compressed text, and what the header's flags say stands behind it."""
    end = len(record)
    for _ in range(bin(flags >> 1).count("1")):
        size = shift = 0
        at = end
        while True:
            at -= 1
            size |= (record[at] & 0x7F) << shift
            shift += 7
            if record[at] & 0x80 or shift >= 28:
                break
        end -= size
    if flags & 1:
        end -= (record[end - 1] & 3) + 1
    return record[:end], record[end:]


def unpack_palmdoc(data):
    out = bytearray()
    i = 0
    while i < len(data):
        c = data[i]
        i += 1
        if 1 <= c <= 8:
            out += data[i : i + c]
            i += c
        elif c < 0x80:
            out.append(c)
        elif c >= 0xC0:
            out += bytes((0x20, c ^ 0x80))
        else:
            pair = (c << 8) | data[i]
            i += 1
            for _ in range((pair & 7) + 3):
                out.append(out[-((pair >> 3) & 0x7FF)])
    return bytes(out)


def tokens(text, words):
    """`text` cut into entries of the dictionary, the longest first. `words`: [(length, set of entries)]"""
    out = []
    i = 0
    while i < len(text):
        word = next(text[i : i + n] for n, known in words if text[i : i + n] in known)
        out.append(word)
        i += len(word)
    return out


def code_lengths(weights):
    heap = [(weight, i, (word,)) for i, (word, weight) in enumerate(weights.items())]
    heapq.heapify(heap)
    serial = len(heap)
    depth = collections.Counter()
    while len(heap) > 1:
        a, b = heapq.heappop(heap), heapq.heappop(heap)
        depth.update(a[2] + b[2])
        heapq.heappush(heap, (a[0] + b[0], serial, a[2] + b[2]))
        serial += 1
    return depth


def main():
    with open(sys.argv[1], "rb") as f:
        data = f.read()
    records = read_records(data)
    header = bytearray(records[0])
    compression, _, _, count = struct.unpack(">HHIH", header[:10])
    if compression != 2:
        sys.exit("not compressed with PalmDOC")
    flags = struct.unpack(">I", header[240:244])[0]
    parts = [split_trailer(r, flags) for r in records[1 : count + 1]]
    texts = [unpack_palmdoc(packed) for packed, _ in parts]
    text = b"".join(texts)

    # Entries: every byte, frequent runs of 4 bytes as they are, and of 9 bytes packed themselves.
    single = {bytes((i,)) for i in range(256)}
    runs = {w for w, _ in collections.Counter(text[i : i + 4] for i in range(0, len(text) - 4, 3)).most_common(1200)}
    nested = {w for w, _ in collections.Counter(text[i : i + 9] for i in range(0, len(text) - 9, 3)).most_common(300)}
    inside = [(4, runs), (1, single)]
    everywhere = [(9, nested)] + inside
    weights = collections.Counter(sorted(single | runs | nested))
    for t in texts:
        weights.update(tokens(t, everywhere))
    for w in sorted(nested):
        weights.update(tokens(w, inside))
    depth = code_lengths(weights)
    order = sorted(depth, key=lambda w: (depth[w], w))

    # Codes count down from all ones; within a length, (highest code - code) is the entry's place among those of it.
    codes = {}
    lowest = [0] * 33
    value = [0] * 33
    last = 1
    first_entry = 0
    for bits in range(1, 33):
        last <<= 1
        value[bits] = last - 1 + first_entry
        for word in (w for w in order if depth[w] == bits):
            last -= 1
            first_entry += 1
            codes[word] = (last, bits)
        lowest[bits] = last

    def pack(words):
        number = size = 0
        for word in words:
            code, bits = codes[word]
            number = (number << bits) | code
            size += bits
        fill = -size % 8
        return (number << fill).to_bytes((size + fill) // 8, "big")

    by_byte = b""
    for top in range(256):
        bits = next((n for n in range(1, 9) if top >> (8 - n) >= lowest[n]), None)
        by_byte += struct.pack(">I", (value[bits] << 8) | 0x80 | bits if bits else 9)
    by_length = b"".join(struct.pack(">II", lowest[n] & 0xFFFFFFFF, value[n] & 0xFFFFFFFF) for n in range(1, 33))
    huff = b"HUFF" + struct.pack(">III", 24, 24, 24 + len(by_byte)) + bytes(8) + by_byte + by_length

    cdics = []
    for at in range(0, len(order), 1 << CDIC_BITS):
        chunk = order[at : at + (1 << CDIC_BITS)]
        offsets = body = b""
        for word in chunk:
            offsets += struct.pack(">H", 2 * len(chunk) + len(body))
            entry = pack(tokens(word, inside)) if word in nested else word
            body += struct.pack(">H", len(entry) | (0 if word in nested else 0x8000)) + entry
        cdics.append(b"CDIC" + struct.pack(">III", 16, len(order), CDIC_BITS) + offsets + body)

    for i, (t, (_, trailer)) in enumerate(zip(texts, parts)):
        records[i + 1] = pack(tokens(t, everywhere)) + trailer
    struct.pack_into(">H", header, 0, HUFFCDIC)
    struct.pack_into(">II", header, 112, len(records), 1 + len(cdics))
    records[0] = bytes(header)
    with open(sys.argv[2], "wb") as f:
        f.write(write_records(data, records + [huff] + cdics))
    print(f"{len(order)} entries in {len(cdics)} records, codes of {min(depth.values())} to {max(depth.values())} bits")


if __name__ == "__main__":
    main()
