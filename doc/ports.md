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
factory.port_labels = {{"result", "Doubled measurement"}};
NodeObject::register_function(&contract::twice, {"twice", "input"}, factory);
NodeObject::register_base<contract::Result, contract::Measurement>();
NodeObject::register_function(&contract::check, {"check", "value"}, {"check"});
```

The stable node IDs are `twice` and `check`. The client shows “Doubled
measurement” on the `result` port. Select each node by its registry key.
The native table contains storage information used by the adapter. The
public discovery reply uses the key alone to identify the definition.

A minimal public definition for an integer operation could look like this.

```json
{
  "double_integer": {
    "node_type": "function",
    "inputs": {
      "input": {"name": "Input", "type": "int", "min_connections": 1}
    },
    "outputs": {
      "result": {"name": "Doubled value", "type": "int"}
    }
  }
}
```

Save an instance as `{"kind":"registered","type":"double_integer"}`.
Connect to its port by ID. The editor and MCP generate the offline
signature from discovery. The service checks used IDs and compatible
types against the live registry before running.

## What the arguments mean

| Declaration | Incoming value | Outgoing value | Ownership |
| --- | --- | --- | --- |
| Object constructor | Constructor parameters | `result` | The constructed node owns the object |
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

A free function takes the operation ID followed by one ID per parameter.
For a method, place the receiver ID immediately after the operation ID.
A non-void operation creates its own output slot. Set
`metadata.output_name = "mesh"` to name the return port `mesh`. The name
`self` is legal when declared explicitly and has no built-in semantics.
Each ID must be unique within its direction. Display labels may repeat.

Register overloads under separate keys such as `space.scalar` and
`space.vector`. Set their `RegistryMetadata::operation` to a common
value to group them in the palette. The operation name is descriptive.
Graph execution always uses the exact key.

## From native registration to an edge

1. The native argument table describes storage. A function result uses
   slot zero. A method result uses slot one after its receiver. These
   slots are removed from the parameter list before calling C++.
2. `NodeObject::descriptor()` exposes ordered `inputs` and `outputs`.
   A port records its ID, label, type, native argument index and output
   bases. An alias records the corresponding input ordinal in
   `passthrough_input`. The descriptor belongs to the node. Re-read it
   after replacing a dynamic interface.
3. Native edges use zero-based ordinals within each direction. Results
   and mutable parameters appear in native argument order. Look up the
   ordinal through the descriptor. A constructor's result refers to the
   constructed node. The owner of a returned value is a separate slot.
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
such as `["4","temperature"]` identifies the child endpoint. Renaming a child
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
types and endpoint IDs. A permutation of the argument table is valid
when its directional indices still refer to the correct endpoints.
The service resolves transparent editor groups separately.

## Check a graph before running it

```sh
coral-cpp -p /path/to/plugin.so register --registry-path node_types.json
coral-cpp -p /path/to/plugin.so validate graph.json
coral-cpp -p /path/to/plugin.so run graph.json
```

The `validate` command loads the plugin, deserializes literal values,
checks topology and types, and requires a provider for every open input.
It does not run the graph, construct the mesh or write run markers.
Plugin initialization can still acquire resources. A successful check
cannot predict a numerical failure during execution.

## Updating a pre-release plugin

Rebuild the plugin against the installed SDK. Assign stable operation IDs
and remove any positional return names from the registration arguments.
Use `make_node("twice")` for operations and `make_string("mesh.vtk")`
for string values. Bind only the inputs. Read results with `get_output`.

Regenerate native graphs from the new descriptors. Every output refers to
a real argument with an explicit ID. Negative indices, inferred returns,
old compiler-dependent operation keys and placeholder result objects have
no translation path. Regenerate saved workflow signatures in Coral after
rebuilding connections. A label change alone requires no graph edits.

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

Use the same Coral checkout as above, with its MCP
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
