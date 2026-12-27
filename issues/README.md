# Coral C++ design notes

These files record decisions and test results for individual branches.
For the current API, use the [Coral C++ README](../README.md) and
[plugin guide](../doc/ports.md). The [workflow contract v1](https://github.com/2listic/coral/blob/main/schemas/workflow-contract-v1.md)
defines the public documents and messages.

| Topic | What to use today | Background |
| --- | --- | --- |
| Operation IDs | Give each overload a stable ID. A label can change independently. | [Signature keys](073-signature-only-functions.md) |
| Results and aliases | Use named ports and `descriptor()`. Constructors, literals and return values default to `result`. | [Result ports and registration](084-result-ports.md) |
| Inheritance and validation | Declare bases with `register_base`. Check the completed graph with `Network::validate()`. | [Inheritance](63-derived-types-multi-level-inheritance/decisions.md) and [edge validation](64-edge-types-are-not-checked-when-a-network-is-loaded/decisions.md) |
| Shared resources | Use `.mutex()` for process-local exclusion and edges for ordering. | [Named mutexes](066-named-execution-mutex.md) |
| Node status | The native CLI writes marker files. Workflow clients locate a node by `node_path`. | [Native identifiers](041-use-qualified_id-to-generate-node-status-files.md) |
| Packaging | The Coral C++ image includes the runtime, SDK and deal.II plugin. | [Container](077-publish-coral-container.md) and [deal.II module](081-package-dealii-backend.md) |
