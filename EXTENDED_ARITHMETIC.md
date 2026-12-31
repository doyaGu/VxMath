# Extended arithmetic

`VXMATH_ENABLE_X87_EMULATION` enables the original evaluation and storage rules
for the covered routines, using a portable integer numerical backend. It defaults to `ON`. The backend
does not use the host's `long double` format or native x87 arithmetic.

```sh
cmake -S . -B build -DVXMATH_ENABLE_X87_EMULATION=ON
cmake --build build --config Release
```

The `deps/libx87` submodule pins the MIT-licensed C implementation from
the `c` branch. VxMath uses its stateful API when callers can observe
accumulated exceptions. The matrix and free vector routines return only
values and use the stateless API with the same precision and rounding
control. Both keep the C types private to the implementation.
VxMath builds independently of IVP. The IVP and VxMath build options remain separate; both
must be enabled for the original physics replay checks.

Coverage is intentionally limited to the scalar interface, the selected matrix
operations, free vector magnitude/normalization and OBB intersection routines
described below. Enabling the option does not rewrite ordinary floating-point
expressions, vector members or every other mathematical routine. Third-party
implementations are outside this coverage. IVP owns its arithmetic interface
and option; neither library selects the other's mode.

Initialize dependencies with `git submodule update --init --recursive`.
Installed CMake packages resolve the shared `libx87::x87` target with
`find_dependency(libx87 CONFIG)`.

## Interface and state

Construct a `VxScalarContext` once per sequence. Its `Load` functions accept
`float`, `double` and `int32_t`. Introduce a scalar before the first arithmetic
operation that needs the selected precision. For example, `math.Load(a - b)`
would already have subtracted two native operands.

```cpp
#include "VxScalar.h"

const VxScalarContext math;
const VxScalar product = math.Load(first) * second;
const float result = (product + offset).ToFloat();
```

`ToFloat()` and `ToDouble()` round at explicit storage boundaries. There is no
implicit conversion back to a native number. With emulation enabled each
16-byte scalar holds its register bits, precision and rounding direction.
A value remains valid after the context changes or goes out of scope.
Operands of an expression must use the same precision and rounding.
With emulation disabled the scalar contains one double.
Neither representation is a file format. Rebuild consumers
when changing the scalar headers or the emulation option.

The context is a snapshot. Construct a new one after changing the control
word. Mixed operands follow the scalar's mode and accept the same three
input types as `Load`. Convert other types explicitly before the expression.
For accumulated exception flags use `VxFloatContext` and the `VxFloat80`
functions inside VxMath.

Keep domain algorithms in their owning module. The scalar interface supplies
arithmetic primitives and explicit storage; it does not implement behaviors,
simulation steps or application formulas.

`Normalize(vector, signedLength)` computes and stores each scaled vector component.
Free normalization and magnitude functions remain library entry points
in both modes, so a caller's instruction set cannot select another implementation.
Supported Release builds retain interprocedural optimization in both modes.
`VxInitializeMathEnvironment` initializes the current thread before
runtime object construction and after external driver initialization. Hosts
call these ordinary interfaces without configuring precision registers.

`VxFloat80.h` is the fixed-format backend interface for numerical implementation
and verification. It is available in emulation builds and provides plain data
structures and functions. `VxFloat80` holds
the significand and combined sign/exponent field. `VxFloatContext` holds precision, rounding
and accumulated exception flags. Neither structure owns resources or allocates
memory.

Value and context alignment remain the same when these headers are included
under a host packing directive. The context keeps its native four-byte
alignment; the value keeps its eight-byte alignment. Header inclusion does
not change the host's packing setting.

Initialize a context before using it:

```cpp
#include "VxFloat80.h"
#include "VxFPUControlWord.h"

VxFloatContext context;
VxFloatInitContext(context, VxGetFPUControlWord());
const VxFloat80 first = VxFloat80Load(context, 1.0f);
const VxFloat80 second = VxFloat80Load(context, 3.0f);
const VxFloat80 quotient = VxFloat80Divide(context, first, second);
const float result = VxFloat80StoreFloat(context, quotient);
```

Alternatively, initialize with an explicit `VxFloatPrecision` and
`VxFloatRounding`. The supported significand precisions are 24, 53 and 64 bits,
with nearest-even, downward, upward and toward-zero rounding. Operations
accumulate the six masked arithmetic exception flags; they do not deliver
hardware exception traps. `VxFloatClearExceptionFlags` clears only those flags.
Each context snapshots its precision and rounding when initialized. Later
thread-control changes affect newly initialized contexts; existing sequences
retain their own settings and exception flags. Flags are local to the context,
not a replacement for the thread's hardware status register.

Loads from binary32, binary64 and signed 32-bit integers are separate from
rounded stores to binary32 and binary64. Register-width values remain
`VxFloat80` between operations. The interface also provides comparison,
square root, signs, integer rounding, scaling, sine, cosine, arctangent,
logarithmic and exponential operations. Transcendental range failures are
reported through the corresponding output argument.

Use `VxFloat80FromBytes` and `VxFloat80ToBytes` for the ten-byte little-endian
extended encoding. Object padding is not part of the encoding. Do not serialize
`sizeof(VxFloat80)` bytes.

The existing `VxGetFPUControlWord`, `VxSetFPUControlWord` and
`VxSetBaseFPUControlWord` API owns thread control. On processors without x87,
the same API maintains a software control word. Native-host IVP uses this API
as well, so precision changes remain consistent across the engine and physics.
These control functions preserve thread-local precision, rounding and exception
settings in both build modes. Disabling emulation removes its numerical objects
and dependency; it does not remove the native environment API or Win32
floating-point ABI transfers.

## Integration and performance

Normal matrix, free-vector and OBB query APIs select their implementation at
build time. Callers continue using `Vx3DMultiplyMatrix`, `Vx3DInverseMatrix`,
`Vx3DRotateVector`, `Vx3DMultiplyMatrixVector`, `Magnitude`, `Normalize` and
`VxIntersect::OBBOBB`. Their original float stores and operation order are part
of the implementation, including zero, overflow and contact boundaries.

With emulation enabled, `Vx3DMatrixFromRotation` reproduces the original SSE
axis normalization before evaluating the matrix in x87 precision. The squared
length sums the binary32 squares in the order (Z + X) + Y. The reciprocal
square root uses the Intel RSQRTSS interval midpoint and an integer rounding
comparison. No host estimate instruction or lookup table is required.
This also affects pivot rotations and quaternions built from an axis and angle.
Native builds retain the double-precision axis normalization. Neither mode
changes the general `VxVector::Normalize` routine.

The axis uses binary32 round-to-nearest independently of the x87 control
word. When the host provides those operations and nonzero components are
between 2^-12 and 2^12, all products stay in range. Otherwise libx87
performs the same binary32 operations.

Axis-angle rotations and the first two Euler angles store both sine and
cosine in binary32. The third Euler cosine remains in its x87 register.
For stored pairs with |angle| between 2^-27 and 4096, the leading 33 bits
of pi/2 multiply the quadrant index exactly. Across at most 2608 quadrants
the split constant differs from the x87 reduction by less than 6e-18.
On the reduced interval the omitted series terms are below 2.7e-14 times
|x| for sine and 1.1e-15 for cosine. The libx87 polynomial errors on
|r| < 1/4 and |d| <= 1/16 are below 2e-18. Including evaluation rounding,
the store checks use 1e-13 times |x| plus 2e-17 for sine and 1e-13 for
cosine. Both interval endpoints must round to the same float. Directed
rounding or uncertainty uses the full software FSIN and FCOS.

For the matrix, nonzero sine and cosine magnitudes of at least 2^-27
keep 1-c exact in binary64 and the products in binary32 range. Hardware
binary32 and binary64 match the 24- and 53-bit nearest-even operations
with the original intermediate stores. At 64 bits, each binary32 product
fits exactly in binary64. The remaining stores use interval checks.
The diagonal error scales with the sum of the operand magnitudes to
allow cancellation. Ambiguous stores and directed rounding use VxScalar.

Binary32 matrix operations use the existing VxMath SIMD abstraction where it
is available, including its SIMDe provider. The scalar implementation evaluates
the same binary32 operations in software. On native SSE2, multiplying two
normal binary32 operands requires at most 48 significant bits and fits the
binary64 exponent range. At 53- and 64-bit precision that exact product
can be loaded into the extended accumulator directly. Other products and
extended sums, divisions and square roots use the integer backend.
Floating-point contraction is disabled, and supported Release
builds enable interprocedural optimization across the numerical sources.

The CMake target exports the selected mode to consumers. Rebuild all consumers
when changing it because the scalar representation depends on that selection.
Both modes export the same scalar arithmetic, matrix operations and
`VxBbox::TransformTo`. Scalar templates, comparisons and sign operations
remain inline in both modes.

`cmake/VxScalar.cmake` also provides `vx_add_scalar_arithmetic(target)` for
hosts that supply a separate vector/matrix ABI. This target shares the same
headers and backend source as full VxMath; it does not replace the host's other
math symbols. Its backend declarations use `VXMATH_SCALAR_STATIC` independently
of the host's existing DLL imports.

VxMath headers and inline files use matching `#ifndef` / `#define` include
guards. New interfaces follow the existing global function naming style.

## Independent verification

The numerical tests do not require SDL or game assets:

```sh
cmake -S tests/numerics -B build/numerics
cmake --build build/numerics --config Release
ctest --test-dir build/numerics -C Release --output-on-failure
```

The same cases run with SIMD enabled and disabled. They check precision,
rounding, exception state, register encoding, original matrix and vector
snapshots, and original OBB query outputs at all three precisions.
`Float80Benchmark` and `Float80ScalarBenchmark` measure the stateful
interface at all three precisions. The standalone libx87 target
`libx87_bench_arithmetic` measures the register operations. `VxMathPerf`
reports `matrix_from_rotation_*` in batches of 8192 rotations. Each batch
changes the pairing of angles and axes. The small and wide ranges extend
to 0.15 and 12 radians respectively, and the right-angle cases use ±pi/2.
`ScalarBenchmark` compares expression throughput with stateful `VxFloat80`
operations. `ScalarNativeBenchmark` uses native double arithmetic as its
reference. Both compare the last 32,768 stored results bit for bit.
`ScalarNativeTest` compiles `VxScalar.cpp` without the rest of VxMath or
libx87 to catch accidental dependencies in the native implementation.

`tests/scalar` exercises the scalar-only provider without SDL or GoogleTest.
Configure the same build directory with `VXMATH_ENABLE_X87_EMULATION` set to
`ON`, `OFF`, then `ON` again to verify consumer rebuilding and backend removal.
