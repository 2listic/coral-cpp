# Inspect the deal.II plugin test output

After configuring the deal.II build described in the
[Coral C++ README](../../../README.md), run this example from the
repository root. It builds a mesh, refines it and keeps the node status
files even when the test passes.

```sh
cmake --build build-dealii --target dealii_backend_tests
(
  cd build-dealii/backends/dealii/tests
  CORAL_KEEP_SUCCEEDED_OUTPUT=1 ./dealii_backend_tests \
    --gtest_filter=dealiiExamples.NetworkStep00
  ls -la test_output/dealiiExamples_NetworkStep00
)
```

The test writes markers such as `.running`, `.succeeded` and `.failed`
for native nodes. For a workflow submitted through Coral, use the
[backend's run status and node paths](https://github.com/2listic/coral/blob/main/schemas/workflow-contract-v1.md#observe-and-control)
to locate the corresponding stage and child nodes.

## Keep or remove files

Tests that use `ScopedTestOutputDir` create `test_output/<test_name>`
relative to the test process's working directory. CTest runs the deal.II
tests from the build directory shown above. A direct invocation uses
your current directory. Each test clears its own directory on entry.
Copy any files you need before repeating the test.

| Variables present in the environment | On success | On failure |
| --- | --- | --- |
| Neither | Remove | Keep |
| `CORAL_KEEP_SUCCEEDED_OUTPUT` | Keep | Keep |
| `CORAL_DELETE_FAILED_OUTPUT` | Remove | Remove |
| Both | Keep | Remove |

The helper checks whether each variable exists. Unset it to restore
the default, since even `0` counts as present. Set `CORAL_KEEP_LONG_TESTS=1`
separately to include cases marked as long.

See [the directory helper](https://github.com/2listic/coral-cpp/blob/main/backends/dealii/tests/test_utils.h)
and [the MPI wrapper](https://github.com/2listic/coral-cpp/blob/main/backends/dealii/tests/dealii_mpi.cc).
Only rank zero manages shared directories in the MPI wrapper.
