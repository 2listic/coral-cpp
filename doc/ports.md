# Plugin ports and Coral v1

The [external plugin](../tools/contract/plugin.cc) doubles an integer and
passes the result to a function accepting a base class. The result has no
default, copy or move constructor. The consumer throws unless it sees 42.
This small example checks invocation, inheritance, discovery and execution
without depending on a numerical solver.

## Register the scientific operation once

Use the normal plugin entry points. Register the parameter types, register
each callable and declare the conversions the plugin supports. Finish
registration before creating nodes, exporting the registry or starting
workers. Here is the essential part of the example.

```cpp
using namespace coral;
NodeObject::register_elementary_type<int>();
RegistryMetadata factory{"twice", "Double the input"};
factory.port_labels = {{"self", "Doubled measurement"}};
NodeObject::register_function(&contract::twice, {"input"}, factory);
NodeObject::register_base<contract::Result, contract::Measurement>();
NodeObject::register_function(&contract::check, {"value"}, {"check"});
```

The stable local output ID is `self`. The client shows “Doubled
measurement”. A translated label can change independently of the edge.
Choose explicit, nonempty IDs for every new parameter. Use
`factory.output_name = "measurement"` to choose another ID for a new
function and use that same key in `port_labels`. Changing an ID on an
existing plugin requires updating its saved edges.

A free function's native registry key still includes its signature. Query
the active registry to resolve overloads. A client should never build that
key by guessing compiler spellings. In C++ use
`make_method_node("twice", &contract::twice)`. In a workflow use the
`type` returned by discovery. A port ID is unique within one node and
direction. Different ports can share the same label.

## What the arguments mean

| Declaration | Incoming value | Outgoing value | Ownership |
| --- | --- | --- | --- |
| Object constructor | Constructor parameters | `self` | The constructed node owns the object |
| Parameter by value or `const T &` | One provider | None | Read during invocation |
| Parameter `T &` | One provider | The same object | Mutations are visible through aliases |
| Function returning `T` | Function parameters | One result plus any mutable parameters | The result slot owns the returned object |
| Non-const method returning `T` | Receiver and parameters | Receiver, result and any mutable parameters | Receiver and result have separate storage |
| Const method returning `T` | Receiver and parameters | Result and any mutable parameters | Receiver is read-only |
| Void operation | Receiver if applicable and parameters | Only mutable references | No result slot |

For a shared receiver, register the handle type and use
`register_shared_method`. A null handle fails before invocation. Keep
the registered names of a handle and its pointee distinct. A callable
returning a raw reference needs a wrapper with explicit ownership.
Use a mutable argument when the intended result is an alias.

With the positional API use `{"twice", "result", "input"}` to name an
explicit free-function result. Use `{"twice", "input"}` to retain the
implicit ID `self`. With `RegistryMetadata::operation` supply just the
parameter IDs. For methods supply the operation ID, receiver ID, result
ID for a non-void method, then the parameter IDs.

## From native registration to an edge

1. The native argument table describes storage. A function result uses
   slot zero. A method result uses slot one after its receiver. These
   slots are removed from the parameter list before calling C++.
2. `NodeObject::descriptor()` exposes ordered `inputs` and `outputs`.
   A port records its ID, label, type, native argument index and output
   bases. An alias records the corresponding input ordinal in
   `passthrough_input`. The descriptor belongs to the node. Re-read it
   after replacing a dynamic interface.
3. Native edges use zero-based ordinals within each direction. The
   implicit free-function result follows mutable arguments to preserve
   the order of historical edges. An explicitly named positional result
   precedes mutable parameters. Always inspect the descriptor.
4. The service publishes maps keyed by ID. It projects the native
   pass-through ordinal to an input ID and exposes configuration fields
   such as a primitive's `value` separately. The saved workflow uses
   named ports. Its JSON object order has no invocation semantics.
5. Validation follows the concrete producer through mutable references.
   If a factory returns `Derived` and a mutator accepts `Base &`, a
   downstream consumer can still request `Derived`. Declare every
   inheritance relationship with `register_base`.

`get_output(i)` returns a node for a value. Before execution a result
slot can exist while `ready()` is false. Invoking a function constructs
a new value in that slot, including immobile prvalues. A consumer bound
to the slot sees the next result. A previously acquired shared pointer
keeps the previous value alive. Prefer `bind_input` and `get_output`
over assembling the argument vector manually.

## Composing native networks

The native interface exposes unconnected ports in ascending child ID,
then local port ordinal, independently for inputs and outputs. A port key
such as `4/temperature` identifies the child endpoint. Renaming a child
does not change that key. Renumbering children can change it. An exposed
mutable argument uses one storage slot referenced from both directions.
A connected mutable input with a free output publishes the resolved
source type.

`Network::validate()` accepts an open interface for composition. It
rejects cycles, incompatible edges, duplicate edges and two providers for
one input. A duplicate connection ID fails at insertion. `run()` also
requires every open input to have a ready compatible value before any
task starts. A parent binds these values directly and retrieves the child
outputs after completion. Unused outputs are allowed. Removing an edge
clears the previous provider. Order multiple mutations of the same
object explicitly through pass-through edges. The scheduler does not
infer a dependency between independent writers.

A serialized native network includes each nested workflow and its
interface. Loading checks the directional ordinals, argument sharing,
types and endpoint IDs where available. Older tables can list arguments
in another order. An older output declared as a base can be supplied by
a concrete subtype. Missing child values and inconsistent bindings fail
during loading. The platform resolves transparent editor groups separately.

## Migrating a plugin

- Rebuild every plugin against the same installed headers and shared core
  as the executable. The C++ object layout changed.
- The native output sentinel `-1` identifies a constructed object.
  Old function descriptions with `output_type` and `-1` are translated
  to a result slot and checked against the registered interface. For
  example, an old output list `[0, -1]` becomes `[1, 0]` when the result
  is inserted at slot zero. The public edges still see the mutable
  argument first and the result second.
- Audit old explicit result names, especially for non-default-constructible
  types where older registrations could discard the name. Retain the
  published ID when updating the registration. If an old graph supplied
  an object to a result slot, decide whether the operation should mutate
  that object. Express observable mutation as a mutable argument. Review
  existing edges before saving the revised graph.
- A service can report a failure at a logical `node_path` before
  submission. The standalone C++ loader can run constructors during
  deserialization. Loading an untrusted plugin or graph is unsafe.
  The native CLI currently provides registration and execution.

## Test the installed SDK

Use a Coral checkout with the v1 conformance suite, Node 22, and a
Python environment containing the service requirements. The CI revision
is pinned in [tests.yml](../.github/workflows/tests.yml). The following
commands start in the coral-cpp source directory. Use an absolute
`CORAL_SOURCE` pointing at the platform checkout.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
CORAL_KEEP_LONG_TESTS=1 ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/sdk"
cmake -S tools/contract -B build-contract -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="$PWD/sdk"
cmake --build build-contract
export PYTHON="$(command -v python3)"
"$PYTHON" -m pip install -r "$CORAL_SOURCE/backend/requirements.txt"
npm ci --ignore-scripts --prefix "$CORAL_SOURCE"
export CORAL_CPP_BINARY="$PWD/sdk/bin/Debug/coral-cpp"
export CORAL_DEALII_PLUGIN="$PWD/sdk/lib/Debug/libcoral_backend_dealii.so"
export CORAL_CONTRACT_PLUGIN="$PWD/build-contract/libcontract.so"
node --test --test-name-pattern='^dealii /|PORTS-' tools/contract/ports.cjs
```

The test uses the real orchestrator, a disposable local profile and
the public schema validators. It discovers the installed plugins, checks
the returned type, submits a workflow, reconnects to its status and tries
missing and incompatible providers. A missing plugin fails the test.

## Test discovery and execution through MCP

Use the companion Coral adapter changes for connected literals and
type-only metadata. This test needs a platform checkout with its MCP
dependencies installed. From the same shell run

```sh
npm run build:mcp --prefix "$CORAL_SOURCE"
node --test tools/contract/mcp.cjs
```

The test creates a temporary profile with a single local executable,
plugin path and plugin ID. The standard Coral server reads the registry
through the orchestrator. There is no separate C++ MCP server or
per-operation tool registration.

1. `describe_node` returns the delegated stage's `child_scope`.
   `search_nodes` lists operations in that scope. Abstract types and
   output-only types remain available for type checking.
2. `add_workflow_node` inserts the stage. Its instance ID supplies the
   editing `path`. Use the type scope for discovery and the instance
   path for editing.
3. `connect_workflow_ports` links the literal 21 to a literal with local
   fallback 7, then to the doubling operation and the base consumer.
4. `validate_workflow`, `submit_workflow` and `inspect_workflow_run`
   verify execution. A successful check requires 42. The fallback alone
   would produce 14.

For a new application, first identify its entry point, inputs, outputs
and a small reproducible reference run. Register wrappers around the
actual operations, build the plugin, configure the target and use this
same discovery sequence. Replace the numerical assertion with a comparison
against the reference output, including tolerances where appropriate.
This procedure still requires a C++ adapter and a configured executable.
