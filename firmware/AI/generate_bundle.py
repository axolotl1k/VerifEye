"""Validate the supplied bundle and emit aligned Flash symbols and reference descriptors."""
import hashlib
import json
import struct
import sys
from pathlib import Path

MODEL_SHA = "9a5f91218e8999ca1bd343fec575de97feb11ba2eceb3df35ecb9994668281fb"


def generate(root):
    manifest = json.loads((root / "manifest.json").read_text())
    labels = json.loads((root / "labels.json").read_text())
    deployment = json.loads((root / "deployment.json").read_text())
    cases = manifest["reference_suite"]
    if labels != deployment["labels"] or len(set(labels)) != 16 or len(cases) != 4:
        raise ValueError("class metadata mismatch")
    lines = ['#include "backend.h"']

    def embed(symbol, path, length, signed=True):
        file = root / path
        data = file.read_bytes()
        digest = hashlib.sha256(data).hexdigest()
        if (len(data) != length or manifest["artifacts"][path] !=
                {"bytes": length, "sha256": digest} or (not signed and digest != MODEL_SHA)):
            raise ValueError(f"invalid length or SHA256: {file}")
        ctype = "int8_t" if signed else "uint8_t"
        lines.append(f"extern const {ctype} {symbol}[{length}];")
        assembly = (f'.pushsection .rodata.{symbol},"a",%progbits\n.balign 16\n'
                    f'.global {symbol}\n.type {symbol},%object\n{symbol}:\n'
                    f'.incbin "{file.as_posix()}"\n.size {symbol},.-{symbol}\n.popsection')
        lines.append(f'__asm__({json.dumps(assembly)});')
        return data

    embed("ai_model", deployment["model"], 60296, signed=False)
    lines.append("#if INFERENCE_DIAGNOSTIC")
    rows = []
    for i, case in enumerate(cases):
        embed(f"ai_input_{i}", case["input"], 48384)
        expected = struct.unpack("16b", embed(f"ai_expected_{i}", case["output"], 16))
        class_id = case["class_id"]
        if (list(expected) != case["output_values"] or expected.index(max(expected)) != class_id
                or labels[class_id] != case["class_name"]):
            raise ValueError(f"invalid reference metadata: {case['class_name']}")
        rows.append(f"    {{ai_input_{i}, ai_expected_{i}, {class_id}}}")
    lines.append("const ai_reference_t ai_references[] = {\n" + ",\n".join(rows) + "\n};")
    lines.append("#endif")
    lines.append("const char *const ai_labels[] = {" + ", ".join(map(json.dumps, labels)) + "};")
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(generate(Path(sys.argv[1])), encoding="utf-8")
