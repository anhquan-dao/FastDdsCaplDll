"""Generate per-topic Fast DDS IDL from the source vAPI DDS XML."""

import argparse
from pathlib import Path
import re
import xml.etree.ElementTree as ET


PRIMITIVES = {
    "boolean": "boolean", "byte": "octet", "int8": "int8", "uint8": "uint8",
    "int16": "short", "uint16": "unsigned short", "int32": "long",
    "uint32": "unsigned long", "int64": "long long",
    "uint64": "unsigned long long", "float32": "float", "float64": "double",
}


def index_types(types):
    result = {}

    def visit(node, scope):
        for child in node:
            if child.tag == "module":
                visit(child, (*scope, child.attrib["name"]))
            elif child.tag in ("struct", "enum"):
                name = "::".join((*scope, child.attrib["name"]))
                if name in result:
                    raise ValueError(f"Duplicate type: {name}")
                result[name] = (scope, child)

    visit(types, ())
    return result


def dependencies(name, indexed, ordered, visiting):
    if name in ordered:
        return
    if name in visiting:
        raise ValueError(f"Cyclic type dependency: {name}")
    if name not in indexed:
        raise ValueError(f"Missing type: {name}")
    visiting.add(name)
    _, node = indexed[name]
    for member in node.findall("member"):
        if member.get("type") == "nonBasic":
            dependencies(member.attrib["nonBasicTypeName"], indexed, ordered, visiting)
    visiting.remove(name)
    ordered.append(name)


def render_type(name, indexed):
    scope, node = indexed[name]
    lines = [f"module {part} {{" for part in scope]
    pad = "  " * len(scope)
    if node.tag == "enum":
        entries = [e.attrib["name"] + (" = " + e.attrib["value"] if "value" in e.attrib else "")
                   for e in node.findall("enumerator")]
        bit_bound = node.get("bit_bound", "32")
        lines += [f"{pad}@bit_bound({bit_bound}) enum {node.attrib['name']} {{ {', '.join(entries)} }};"]
    else:
        lines.append(f"{pad}struct {node.attrib['name']} {{")
        for member in node.findall("member"):
            kind = member.attrib["type"]
            if kind == "nonBasic":
                data_type = "::" + member.attrib["nonBasicTypeName"]
            elif kind == "string":
                bound = member.get("stringMaxLength")
                data_type = f"string<{bound}>" if bound else "string"
            else:
                data_type = PRIMITIVES[kind]
            if "sequenceMaxLength" in member:
                data_type = f"sequence<{data_type}, {member.attrib['sequenceMaxLength']}>"
            dims = member.get("arrayDimensions", "")
            suffix = "".join(f"[{n}]" for n in re.findall(r"\d+", dims))
            key = "@key " if member.get("key", "false").lower() == "true" else ""
            lines.append(f"{pad}  {key}{data_type} {member.attrib['name']}{suffix};")
        lines.append(f"{pad}}};")
    lines.extend("};" for _ in scope)
    return "\n".join(lines)


def flattened_fields(type_name, indexed, prefix="", visiting=()):
    if type_name in visiting:
        raise ValueError(f"Cyclic payload field: {type_name}")
    _, node = indexed[type_name]
    fields = []
    for member in node.findall("member"):
        path = f"{prefix}::{member.attrib['name']}" if prefix else member.attrib["name"]
        nested = member.get("nonBasicTypeName") if member.get("type") == "nonBasic" else None
        if (nested and indexed[nested][1].tag == "struct"
                and "sequenceMaxLength" not in member.attrib
                and "arrayDimensions" not in member.attrib):
            fields.extend(flattened_fields(nested, indexed, path, (*visiting, type_name)))
        else:
            fields.append(path)
    return fields


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("xml", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    root = ET.parse(args.xml).getroot()
    indexed = index_types(root.find("types"))
    power_payload = indexed["sdv_energy_power_system_base::VapiPowerSystemBasePowerState"][1]
    power_members = {member.get("name"): member for member in power_payload.findall("member")}
    power_field = power_members["power_state"]
    power_enum_name = power_field.get("nonBasicTypeName")
    if (power_field.get("type") != "nonBasic" or power_enum_name != "sdv_api_common::power_system::PowerState"):
        raise ValueError("ACTUAL_POWER_STATE power_state must use the PowerState enum")
    power_enum = indexed[power_enum_name][1]
    if power_enum.tag != "enum" or power_enum.get("bit_bound", "32") != "32":
        raise ValueError("ACTUAL_POWER_STATE PowerState enum must be 32-bit")
    if power_members["area_id"].get("type") != "uint32":
        raise ValueError("ACTUAL_POWER_STATE area_id must remain uint32")
    registrations = {x.attrib["name"]: x.attrib["type_ref"]
                     for x in root.iter("register_type")}
    args.output.mkdir(parents=True, exist_ok=True)
    manifest = []
    seen_topics = {}
    for topic in root.iter("topic"):
        name = topic.attrib["name"]
        if not re.fullmatch(r"[A-Za-z_][A-Za-z_0-9]*", name):
            raise ValueError(f"Unsafe topic name: {name}")
        type_name = registrations[topic.attrib["register_type_ref"]]
        if name in seen_topics:
            if seen_topics[name] != type_name:
                raise ValueError(f"Conflicting registrations for topic {name}")
            continue
        seen_topics[name] = type_name
        ordered = []
        dependencies(type_name, indexed, ordered, set())
        idl = "// Generated from VAPI-DDS XML; do not edit.\n\n"
        idl += "\n\n".join(render_type(item, indexed) for item in ordered) + "\n"
        filename = name + ".idl"
        (args.output / filename).write_text(idl, encoding="utf-8", newline="\n")
        manifest.append(f"{name}\t{type_name}\t{filename}")
    (args.output / "topics.tsv").write_text("\n".join(manifest) + "\n", encoding="utf-8", newline="\n")
    header = ["// Generated from vAPI DDS XML; do not edit.", "#pragma once",
              "struct FallbackTopic { const char* topic; const char* type; const char* idl; unsigned members; };",
              "constexpr FallbackTopic kFallbackTopics[] = {"]
    for line in manifest:
        topic_name, type_name, filename = line.split("\t")
        member_count = len(indexed[type_name][1].findall("member"))
        header.append(f'  {{"{topic_name}", "{type_name}", "{filename}", {member_count}}},')
    header.append("};")
    (args.output / "FallbackCatalog.h").write_text("\n".join(header) + "\n", encoding="utf-8", newline="\n")
    field_header = ["// Generated from vAPI DDS XML; do not edit.", "#pragma once",
                    "struct FallbackTopicFields { unsigned start; unsigned count; };",
                    "constexpr FallbackTopicFields kFallbackTopicFields[] = {"]
    all_fields = []
    for line in manifest:
        _, type_name, _ = line.split("\t")
        fields = sorted(flattened_fields(type_name, indexed))
        field_header.append(f"  {{{len(all_fields)}, {len(fields)}}},")
        all_fields.extend(fields)
    field_header.append("};")
    field_header.append("constexpr const char* kFallbackFieldNames[] = {")
    field_header.extend(f'  "{name}",' for name in all_fields)
    field_header.append("};")
    (args.output / "FallbackFieldCatalog.h").write_text(
        "\n".join(field_header) + "\n", encoding="utf-8", newline="\n")
    print(f"Generated IDL for {len(manifest)} topics from {args.xml}")


if __name__ == "__main__":
    main()
