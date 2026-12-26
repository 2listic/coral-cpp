# Issue #66 · Serialize calls that share process state

[Issue #66](https://github.com/2listic/coral-cpp/issues/66) describes two
independent constructors entering the same library registry. A data edge
between them would invent a dependency. Instead, the plugin declares the
shared resource with `Registration::mutex()`.

## Implementation

- [x] Adapt the shared recursive mutex pool proposed in
  [#83](https://github.com/2listic/coral-cpp/pull/83) to the current
  declaration API. Keep the pool inside the compiled core.
- [x] Store the lock in the native initializer and acquire it around the
  executor call. Preserve public discovery and workflow data.
- [x] Test same-key exclusion, independent calls, reentrancy, exceptions
  and invalid declarations. Document the [plugin contract](../doc/ports.md).

The backend owns resource names and selects the operations to protect.
The core has no knowledge of parameter files or library-specific classes.
