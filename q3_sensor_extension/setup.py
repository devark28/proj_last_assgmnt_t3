from setuptools import setup, Extension

module = Extension(
    "sensor_analysis",
    sources=["sensor_analysis.c"]
)

setup(
    name="sensor_analysis",
    version="1.0",
    description="CPython C extension for smart agriculture sensor statistics",
    ext_modules=[module]
)
