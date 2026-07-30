# Q3: `sensor_analysis` Python C Extension

A CPython extension module that does all the numerical work for a set of IoT sensor readings (soil moisture, temperature, humidity, ...) in C, so a Python caller never has to loop over thousands of samples in the interpreter. It exposes five functions: `average`, `range_value`, `variance`, `count_above`, and `statistics`.

## Build and run

```bash
python3 setup.py build_ext --inplace
python3 test_sensor_analysis.py
```

`build_ext --inplace` compiles `sensor_analysis.c` and drops `sensor_analysis.cpython-*.so` next to it, which is enough for `import sensor_analysis` to work from the same directory. Full output of both commands is in `outputs/test_run.txt`.

## How Python objects reach C, and back

Every function receives its arguments as a `PyObject* args` tuple and starts with `PyArg_ParseTuple`. Format `"O"` pulls out the raw `data` object (`average`, `range_value`, `variance`, `statistics`); `count_above` uses `"Od"` to additionally pull `limit` straight into a C `double`, since that conversion is unambiguous.

`data` itself is validated and unwrapped by one shared helper, `fast_sequence_from`:

```c
if (!PyList_Check(data) && !PyTuple_Check(data)) {
    PyErr_SetString(PyExc_TypeError, "data must be a list or tuple of numbers");
    return NULL;
}
return PySequence_Fast(data, "data must be a list or tuple of numbers");
```

`PySequence_Fast` is the reason there's no manual array copy anywhere in this module: when its argument is already a list or tuple (guaranteed by the check above), it returns a *new reference to the same object*, not a duplicate of its contents. So "unwrapping" a Python list of 10,000 readings costs one refcount increment, not a 10,000-element copy. Individual elements are then read with `PySequence_Fast_GET_ITEM`, which returns a **borrowed** reference directly into the list/tuple's existing internal array - nothing is allocated or copied per element either. Each element is type-checked (`PyFloat_Check` / `PyLong_Check`) before `PyFloat_AsDouble` converts it to a C `double`; anything else raises `TypeError` naming the offending index.

Results go back to Python as freshly built objects: `PyFloat_FromDouble` for the four numeric functions, and for `statistics`, a `PyDict_New()` populated with `PyDict_SetItemString` - the same dict-building pattern as `day4/meminspector.c`'s `inspect()`, just with one dict instead of one per list entry.

## Memory management

The module allocates nothing beyond the Python objects it must return. `Py_DECREF(seq)` releases the reference `PySequence_Fast` handed back once a function is done reading from it (on every exit path, including the error ones, since `PySequence_Fast` is the only "resource" this module ever acquires). There is no `malloc`, `free`, or intermediate C array anywhere in `sensor_analysis.c` - every computation (sum, min/max, count) is folded into a running C variable as the sequence is walked, which is why "avoid unnecessary dynamic memory allocation" is satisfied trivially rather than by an optimization pass.

## Formulas and complexity

| Function | Formula | Complexity |
|---|---|---|
| `average(data)` | `sum(x) / n` | O(n), one pass |
| `range_value(data)` | `max(x) - min(x)` | O(n), one pass |
| `variance(data)` | `sum((x - mean)^2) / (n - 1)` (sample variance) | O(n), two passes |
| `count_above(data, limit)` | count of `x > limit` | O(n), one pass |
| `statistics(data)` | `{samples: n, average, minimum, maximum}` | O(n), one pass |

## Numerical accuracy

`variance` is the one function that makes two passes over the data instead of one. The single-pass alternative - accumulating `sum(x)` and `sum(x*x)` together and computing `variance = sum(x*x)/n - mean*mean` - is a well-known source of catastrophic cancellation: when readings cluster tightly around a large mean (e.g. temperatures around 20.0), `sum(x*x)/n` and `mean*mean` are both large, nearly equal numbers, and subtracting them destroys most of the significant digits in the result. Computing the mean first and then summing `(x - mean)^2` keeps every quantity being added small and close to the true variance, at the cost of reading the sequence twice - a fixed 2x constant, not a complexity class change (still O(n)).

## Input validation and edge cases

- Non-list/tuple `data` (e.g. a string, a generator, a single number) raises `TypeError` before any element is inspected.
- A non-numeric element anywhere in `data` raises `TypeError` naming its index, rather than failing silently or crashing on a bad `PyFloat_AsDouble` call.
- Empty `data` raises `ValueError` for `average`, `range_value`, and `statistics` (there is no mean of zero readings).
- `variance` additionally requires at least two readings, since dividing by `n - 1` for `n = 1` would divide by zero; this is checked explicitly rather than left to produce `inf` or a C-level divide fault.
- A single-element dataset is a valid boundary case for `range_value` (`0.0`, since max equals min) and `count_above` (a normal comparison) - both are exercised in `test_sensor_analysis.py`.

## Test program

`test_sensor_analysis.py` calls every function against a `list` and a `tuple` of readings, prints every result, and then exercises four invalid/boundary cases: an empty dataset, a single-element `variance` call, a non-sequence argument, and a sequence containing a non-numeric element. Captured output:

```
average([]) raised ValueError: data must not be empty
variance([5.0]) raised ValueError: variance requires at least two readings
average('not a sequence') raised TypeError: data must be a list or tuple of numbers
average([1.0, 2.0, 'three']) raised TypeError: element 2 is not a number
count_above single reading, no matches: 0
range_value single reading (should be 0.0): 0.0
```

`variance` was cross-checked against Python's own `statistics.variance` on the same data and matches to floating-point precision (`67.07238095238097` vs. `67.07238095238095`), confirming the sample-variance formula (`n - 1` denominator, not `n`) is implemented correctly.
