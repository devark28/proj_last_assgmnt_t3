#define PY_SSIZE_T_CLEAN
#include <Python.h>

/* Validates that data is a list or tuple and wraps it as a PySequence_Fast.
   PySequence_Fast does not copy the underlying storage when the object is
   already a list or tuple, so this never allocates a new buffer for the
   readings themselves -- it only creates a new reference to the object. */
static PyObject* fast_sequence_from(PyObject* data) {
    if (!PyList_Check(data) && !PyTuple_Check(data)) {
        PyErr_SetString(PyExc_TypeError, "data must be a list or tuple of numbers");
        return NULL;
    }
    return PySequence_Fast(data, "data must be a list or tuple of numbers");
}

/* Reads element i out of a PySequence_Fast as a C double. PySequence_Fast_GET_ITEM
   returns a borrowed reference, so there is nothing to release here. */
static int sequence_get_double(PyObject* seq, Py_ssize_t i, double* out) {
    PyObject* item = PySequence_Fast_GET_ITEM(seq, i);
    if (!PyFloat_Check(item) && !PyLong_Check(item)) {
        PyErr_Format(PyExc_TypeError, "element %zd is not a number", i);
        return 0;
    }
    *out = PyFloat_AsDouble(item);
    return 1;
}

static int require_non_empty(Py_ssize_t n) {
    if (n == 0) {
        PyErr_SetString(PyExc_ValueError, "data must not be empty");
        return 0;
    }
    return 1;
}

/* average(data): arithmetic mean, sum(x) / n. O(n). */
static PyObject* sensor_average(PyObject* self, PyObject* args) {
    PyObject* data;
    if (!PyArg_ParseTuple(args, "O", &data)) {
        return NULL;
    }
    PyObject* seq = fast_sequence_from(data);
    if (!seq) {
        return NULL;
    }
    Py_ssize_t n = PySequence_Fast_GET_SIZE(seq);
    if (!require_non_empty(n)) {
        Py_DECREF(seq);
        return NULL;
    }

    double sum = 0.0;
    for (Py_ssize_t i = 0; i < n; i++) {
        double value;
        if (!sequence_get_double(seq, i, &value)) {
            Py_DECREF(seq);
            return NULL;
        }
        sum += value;
    }
    Py_DECREF(seq);
    return PyFloat_FromDouble(sum / (double)n);
}

/* range_value(data): max(x) - min(x), tracked in a single pass. O(n). */
static PyObject* sensor_range_value(PyObject* self, PyObject* args) {
    PyObject* data;
    if (!PyArg_ParseTuple(args, "O", &data)) {
        return NULL;
    }
    PyObject* seq = fast_sequence_from(data);
    if (!seq) {
        return NULL;
    }
    Py_ssize_t n = PySequence_Fast_GET_SIZE(seq);
    if (!require_non_empty(n)) {
        Py_DECREF(seq);
        return NULL;
    }

    double min_value, max_value;
    if (!sequence_get_double(seq, 0, &min_value)) {
        Py_DECREF(seq);
        return NULL;
    }
    max_value = min_value;

    for (Py_ssize_t i = 1; i < n; i++) {
        double value;
        if (!sequence_get_double(seq, i, &value)) {
            Py_DECREF(seq);
            return NULL;
        }
        if (value < min_value) min_value = value;
        if (value > max_value) max_value = value;
    }
    Py_DECREF(seq);
    return PyFloat_FromDouble(max_value - min_value);
}

/* variance(data): sample variance, sum((x - mean)^2) / (n - 1).
   Needs the mean first, so this makes two passes over the data rather than
   using the single-pass sum-of-squares-minus-square-of-sum identity -- that
   identity subtracts two large, close numbers when readings cluster around
   a large mean, which loses precision. Two passes over the same values
   (still O(n), just with a factor of two) keeps every subtraction small. */
static PyObject* sensor_variance(PyObject* self, PyObject* args) {
    PyObject* data;
    if (!PyArg_ParseTuple(args, "O", &data)) {
        return NULL;
    }
    PyObject* seq = fast_sequence_from(data);
    if (!seq) {
        return NULL;
    }
    Py_ssize_t n = PySequence_Fast_GET_SIZE(seq);
    if (n < 2) {
        Py_DECREF(seq);
        PyErr_SetString(PyExc_ValueError, "variance requires at least two readings");
        return NULL;
    }

    double sum = 0.0;
    for (Py_ssize_t i = 0; i < n; i++) {
        double value;
        if (!sequence_get_double(seq, i, &value)) {
            Py_DECREF(seq);
            return NULL;
        }
        sum += value;
    }
    double mean = sum / (double)n;

    double squared_diff_sum = 0.0;
    for (Py_ssize_t i = 0; i < n; i++) {
        double value;
        sequence_get_double(seq, i, &value); /* already validated above */
        double diff = value - mean;
        squared_diff_sum += diff * diff;
    }
    Py_DECREF(seq);
    return PyFloat_FromDouble(squared_diff_sum / (double)(n - 1));
}

/* count_above(data, limit): number of readings strictly greater than limit. O(n). */
static PyObject* sensor_count_above(PyObject* self, PyObject* args) {
    PyObject* data;
    double limit;
    if (!PyArg_ParseTuple(args, "Od", &data, &limit)) {
        return NULL;
    }
    PyObject* seq = fast_sequence_from(data);
    if (!seq) {
        return NULL;
    }
    Py_ssize_t n = PySequence_Fast_GET_SIZE(seq);

    long count = 0;
    for (Py_ssize_t i = 0; i < n; i++) {
        double value;
        if (!sequence_get_double(seq, i, &value)) {
            Py_DECREF(seq);
            return NULL;
        }
        if (value > limit) {
            count++;
        }
    }
    Py_DECREF(seq);
    return PyLong_FromLong(count);
}

/* statistics(data): {"samples", "average", "minimum", "maximum"} in one pass. O(n). */
static PyObject* sensor_statistics(PyObject* self, PyObject* args) {
    PyObject* data;
    if (!PyArg_ParseTuple(args, "O", &data)) {
        return NULL;
    }
    PyObject* seq = fast_sequence_from(data);
    if (!seq) {
        return NULL;
    }
    Py_ssize_t n = PySequence_Fast_GET_SIZE(seq);
    if (!require_non_empty(n)) {
        Py_DECREF(seq);
        return NULL;
    }

    double sum = 0.0, min_value, max_value;
    if (!sequence_get_double(seq, 0, &min_value)) {
        Py_DECREF(seq);
        return NULL;
    }
    max_value = min_value;
    sum = min_value;

    for (Py_ssize_t i = 1; i < n; i++) {
        double value;
        if (!sequence_get_double(seq, i, &value)) {
            Py_DECREF(seq);
            return NULL;
        }
        sum += value;
        if (value < min_value) min_value = value;
        if (value > max_value) max_value = value;
    }
    Py_DECREF(seq);

    PyObject* result = PyDict_New();
    if (!result) {
        return NULL;
    }
    PyDict_SetItemString(result, "samples", PyLong_FromSsize_t(n));
    PyDict_SetItemString(result, "average", PyFloat_FromDouble(sum / (double)n));
    PyDict_SetItemString(result, "minimum", PyFloat_FromDouble(min_value));
    PyDict_SetItemString(result, "maximum", PyFloat_FromDouble(max_value));
    return result;
}

static PyMethodDef SensorAnalysisMethods[] = {
    {"average", sensor_average, METH_VARARGS, "Arithmetic mean of a list/tuple of readings."},
    {"range_value", sensor_range_value, METH_VARARGS, "Difference between the largest and smallest reading."},
    {"variance", sensor_variance, METH_VARARGS, "Sample variance (divides by n - 1) of the readings."},
    {"count_above", sensor_count_above, METH_VARARGS, "Count of readings strictly greater than a limit."},
    {"statistics", sensor_statistics, METH_VARARGS, "Dict of samples, average, minimum, and maximum."},
    {NULL, NULL, 0, NULL}
};

static struct PyModuleDef sensor_analysis_module = {
    PyModuleDef_HEAD_INIT,
    "sensor_analysis",
    "C extension for statistics over IoT sensor readings.",
    -1,
    SensorAnalysisMethods
};

PyMODINIT_FUNC PyInit_sensor_analysis(void) {
    return PyModule_Create(&sensor_analysis_module);
}
