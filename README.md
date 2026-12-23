# Fast DDS bridge

This folder has two layers:

- `FastDdsBridgeCore` is a CANoe-independent C++ library. `FastDdsBridge.dll`
  exposes a small C ABI (`DdsBridgeC.h`) for other programs; the CLI prints
  newline-delimited JSON and is useful before CANoe integration.
- `FastDdsCaplDll` and `FastDdsBridgeNode.can` adapt the same core to CANoe.
  They use the `Abstract` distributed objects in `DdsBridge.vcdl` for commands,
  status and records. They do not use system variables. The vCDL objects are
  local CANoe objects; no bridge command or record is published onto DDS.
- `FastDdsJsonMap.dll` is a standalone JSON helper. Its C ABI is declared in
  `FastDdsJsonMap.h`; it has no CANoe or Fast DDS dependency.

## JSON field map

Pass a bridge JSON record or its `data` object to `FastDdsJsonMapCreate` and
release the returned handle with `FastDdsJsonMapDestroy`. `FastDdsJsonMapCount`,
`FastDdsJsonMapKey`, and `FastDdsJsonMapValue` enumerate sorted entries;
`FastDdsJsonMapFind` looks up one path. Key, value, and lookup functions return
the required UTF-8 buffer size **including** the terminating NUL. Pass a null
output pointer or a zero capacity to query the size, then allocate and call
again. A return value of zero means invalid handle, index, or key.

Nested struct fields use `::`, and arrays use `[index]`. An enum keeps one
field path: `FastDdsJsonMapValue` returns its numeric value, while
`FastDdsJsonMapEnumName` returns its symbolic name for the same index (or zero
for a non-enum). For example, `power_state` returns `4` and
`sdv_api_common::power_system::Driving` separately. The CAPL adapter exposes
the name as `FastDdsJsonEnumName`; the panel value and DataMonitoring value
show the numeric value, and the Write window reports both. The bridge record's envelope
(`topic`, `receive_time`, and `valid_data`) is excluded from the map; pass that
information separately if needed.
`FastDdsJsonMapTopic` and `FastDdsJsonMapReceiveTime` read those two string
envelope fields from a parsed bridge record. They return the required UTF-8
capacity including NUL, or zero when absent. The CAPL adapter exposes them
after `FastDdsJsonParse` as `FastDdsJsonTopic` and `FastDdsJsonReceiveTime`.
`receive_time` is the bridge computer's local reception time, not the DDS
writer's source-clock timestamp.

The core creates an external DDS participant on the selected domain, discovers
the selected writer's XTypes `TypeObject` when available, builds a `DynamicType`, and receives
samples with a reliable, transient-local, keep-last-depth-1 reader. It emits
the complete Fast DDS DynamicData JSON value in a record containing `topic`,
`receive_time`, `valid_data` and `data`. Status records use `event` and `detail`.
The CLI prints each JSON record and, when it contains `data`, prints the sample
fields as indented JSON. A writer match alone does not produce a sample; the
writer must publish or have a retained sample available.
For packet-level debugging, `FastDdsBridgeCli.exe --diagnose <domain> <topic>`
prints the reader's unread-sample count every three seconds. To decode a
Wireshark `rtps.issueData` hex value without a network connection, run
`FastDdsBridgeCli.exe --decode-hex <topic> <hex>`. The bridge forwards Fast DDS
subscriber-level `on_data_on_readers` notifications to its data readers so
received samples are drained and reported.
`FastDdsStart` also creates a discovery participant that tracks announced
writers across all topics, independently of the selected data reader. Removed
writers are removed from the list. The recorded IP is an advertised IPv4
unicast locator; it may be empty when none was announced. It is not a
packet-capture source address.
`FastDdsSelectTopic` and `DdsBridgeSubscribe` retain their replace-all behavior.
`FastDdsAddTopic` / `DdsBridgeAddTopic` add another reader while existing
readers remain active; repeated adds of the same topic are idempotent.
`FastDdsRemoveTopic` / `DdsBridgeRemoveTopic` close one reader, and
`FastDdsUnsubscribe` / `DdsBridgeUnsubscribe` close all readers. The core
interleaves records from monitored topics in one queue-facing API; each JSON
record carries its own `topic` field. A separate discovery participant still
tracks all announced writers. Each monitored topic uses its own DDS participant
and reader so its type and QoS state remain independent.
The CAPL node drains up to 32 records every 50 ms. If one record exceeds its
32 KiB buffer, it reports and discards that record so other topics continue
to be delivered.
Use the DDS topic name from `canoe/CAPL/VAPIDDS_TopicDictionary.cin`, not its
CANoe object path. The workspace's vCDL uses domain 30. This separate reader
does not populate CANoe's DDS Trace.

## Build

Requires CMake, an x64 C++ compiler, and Fast DDS 3.x with CMake package and
runtime DLLs. The CAPL adapter additionally requires Vector CAPL DLL headers.

```powershell
./Build-FastDdsCaplDll.ps1 -CMakePrefixPath <FastDDS-prefix>
./Build-FastDdsCaplDll.ps1 -CoreOnly -CMakePrefixPath <FastDDS-prefix>
./Build-FastDdsCaplDll.ps1 -VcpkgRoot <vcpkg-root>
```

The build script reads `schema/VAPI-DDS_0.7.2.xml`, generates a compiled topic/type
catalog and per-topic IDL for the 882 unique topic names, and packages the IDL
under `artifacts/builds/fallback-schema`. If the writer supplies no usable
`TypeObject`, the bridge loads the selected topic's generated IDL and checks
the discovered type name against the XML registration. Use `-VapiXml` to build
from a newer authoritative XML. Deploy `fallback-schema` beside the DLL and
CLI. The build validates the `ACTUAL_POWER_STATE` fallback; other generated
topics can be checked with `FastDdsBridgeCli.exe --validate-schema <topic>`.
For `ACTUAL_POWER_STATE`, the XML defines a struct: `power_state` is a 32-bit
signed enum, while the keyed `area_id` is `uint32`. The generator emits an
explicit 32-bit enum bound and fails the build if these source types change.

The first command produces the standalone DLL, CLI, static C++ library and
CAPL DLL under `artifacts/builds`. `-CoreOnly` omits the CAPL DLL. The script
also copies the matching Fast DDS runtime DLLs into that directory. The core has no Fast DDS-Gen
or topic-specific IDL requirement when the publisher supplies a usable
TypeObject. The XML fallback is generated automatically; vCDL alone is not a
Fast DDS type definition. Type name matching and local schema parsing do not
prove that the remote wire type and QoS match; validate samples on the bench.
If CANoe compiles a copy of `FastDdsBridgeNode.can` from another folder, use
`-OutputDirectory <that-folder>` when building and load the `.can` file from
that bundle. The `.vmodule` resolves `FastDdsCaplDll.dll` beside itself. An
older DLL in another deployment folder will not expose newly added CAPL
functions. Reload the CAPL library or restart CANoe after replacing a DLL that
was already loaded.

## CANoe integration

Import `DdsBridge.vcdl` into Communication Setup and compile
`FastDdsBridgeNode.can` as a node/application model. Keep `FastDdsCaplDll.vmodule`,
`FastDdsCaplDll.dll`, `FastDdsJsonMap.dll`, and the copied Fast DDS runtime DLLs beside that CAPL file.
The node loads the x64 DLL through the vmodule manifest, following the CANoe 19
CAPL DLL sample. It owns one external DDS
reader and polls the CAPL DLL. The Test Executive writes
`FastDdsBridge::testExecutiveCommand` and a manual client writes
`FastDdsBridge::manualCommand`; write `operation` and `topicName` before
incrementing `requestSequence`. Read `result.acceptedSource` and
`result.acceptedSequence` for acknowledgement. The Test Executive should
acquire the test lease (operation 2) before a test and release it (operation 3)
in teardown. Manual requests are rejected while the lease is held.
For vCDL commands, operation `1` selects one topic and replaces current
subscriptions; operation `4` adds the named topic; operation `5` removes only
the named topic; operation `0` removes all. `result.activeTopic` is the last
requested topic, while `result.recordJson.topic` identifies each received
record. `FastDdsSubscriptionCount()` reports the number of monitored topics.

### CAPL topic and writer lists

The CAPL DLL exposes the XML-defined catalog through `FastDdsTopicCount()`,
`FastDdsTopicName(index, capacity, byteBuffer)`, and
`FastDdsTopicType(index, capacity, byteBuffer)`. The current XML generates 882
topics. This catalog changes only when the bridge is rebuilt with another XML.
`FastDdsTopicFieldCount(topicIndex)` and
`FastDdsTopicFieldName(topicIndex, fieldIndex, capacity, byteBuffer)` expose
all flattened field paths for a defined topic in the same sorted order used
by the received-record JSON map. They come from the XML at build time, so
the CANoe panel can show field names before a sample arrives. Arrays are
represented by their container path until a sample supplies element indices.
The DLL does not limit retrieval to the panel's five visible rows: callers
can request any field index from `0` to `FastDdsTopicFieldCount(topicIndex) - 1`.
To retrieve a desired number, iterate up to the smaller of that number and
the returned count. The caller chooses its own page or starting index.
Use `FastDdsTopicWriterCount(topicIndex, ipLength, ipBytes)` to check whether a
defined topic currently has a discovered writer. It returns the number of
distinct writer GUIDs, `0` if none are announced, `-1` for an invalid catalog
index, or `-2` for an invalid IP argument. Pass `ipLength = 0` to check all
advertised IPs. For example, after `FastDdsStart`, a CAPL loop can call
`FastDdsTopicWriterCount(i, 0, emptyIpBytes)` for each `i` from `0` to
`FastDdsTopicCount() - 1` and display only topics with a positive count.
Discovery takes time; zero means no writer is currently known to this bridge,
not that a writer can never exist.
Press `w` in `FastDdsBridgeNode.can` to print each defined topic with at least
one discovered writer and a summary count to the CANoe Write window.

After `FastDdsStart`, call `FastDdsWriterCount(ipLength, ipBytes)` to snapshot
currently discovered writers. Set `ipLength` to zero for all writers, or pass
the bytes of an IPv4 address to match that advertised unicast address exactly.
Enumerate the snapshot with `FastDdsWriterTopic(index, capacity, byteBuffer)`,
`FastDdsWriterType(...)`, `FastDdsWriterGuid(...)`, and `FastDdsWriterIp(...)`.
Each index represents a writer and advertised IP pair; a writer advertising
multiple IPs appears more than once. Take a new snapshot to see later changes.

Indexed copy calls return the required byte capacity **including** the NUL,
or zero for an invalid index. They copy only when the byte array is large
enough. `FastDdsWriterCount` returns `-1` for an invalid IP argument. Convert
the returned NUL-terminated UTF-8 bytes to a CAPL string as done for
`FastDdsNextRecord` in `FastDdsBridgeNode.can`.

The adapter places each complete NDJSON record in `result.recordJson` and then
increments `recordSequence`, including for key `a` subscriptions and status
records. Consumers must observe the sequence to avoid missing updates. For a
distributed-object trace, connect the bridge node's `FastDdsBridge::result`
provider to a matching consumer on the CANoe virtual network in Communication
Setup, then enable the distributed-object events in the Trace window. An
unconnected provider can produce "no matching target connected" warnings and
will not deliver updates to another node. `recordJson` is a string containing
the complete DDS bridge record; it is not a typed DDS object in CANoe. The
CAPL adapter currently has a 32 KiB record buffer; it
reports an error for larger records instead of silently truncating them. The
standalone C ABI and CLI do not have this CAPL buffer limit.

For a standalone Write-window check, press `a` while this CAPL node has keyboard
focus. It adds `SDV_ENERGY_POWER_SYSTEM_BASE_POWERSYSTEMBASE_ACTUAL_POWER_STATE`
and prints each JSON record followed by flattened `key = value` fields. Nested
keys use `::`; enum fields report their symbolic name and numeric value separately. This debug
path also updates `FastDdsBridge::result.activeTopic`, `recordJson`, and
`recordSequence` so a connected distributed-object consumer can trace the same
records. A subsequent vCDL command returns to the normal bridge path; use
operation `1` to replace all monitored topics.

## Verification before replacing the existing panel receiver

1. Run the CLI on domain 30 against a live scalar RX topic and inspect a valid
   sample with `topic`, timestamp and actual fields.
2. Run it against an `ACTUAL_STATE_CODES` topic and verify every sequence item.
3. Test topic switching, late join with retained data, missing TypeObject,
   incompatible QoS, and writer loss.
4. Import/compile the vCDL and node in CANoe, then verify manual and executive
   commands, lease rejection, complete JSON and acknowledgement.

Do not remove the existing CAPL topic handlers until those bench checks pass.
No `.vsysvar`, `.vxp` or `.xvp` file is changed by this submodule.
