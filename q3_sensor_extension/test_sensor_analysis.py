import sensor_analysis

soil_moisture = [42.5, 38.1, 55.0, 60.2, 47.8, 39.9, 51.3]
temperature = (18.2, 19.5, 21.0, 17.8, 22.4)

print("soil_moisture readings:", soil_moisture)
print("average:", sensor_analysis.average(soil_moisture))
print("range_value:", sensor_analysis.range_value(soil_moisture))
print("variance:", sensor_analysis.variance(soil_moisture))
print("count_above(50):", sensor_analysis.count_above(soil_moisture, 50))
print("statistics:", sensor_analysis.statistics(soil_moisture))

print()
print("temperature readings (tuple):", temperature)
print("average:", sensor_analysis.average(temperature))
print("statistics:", sensor_analysis.statistics(temperature))

print()
print("Boundary and invalid input checks:")

try:
    sensor_analysis.average([])
except ValueError as exc:
    print("average([]) raised ValueError:", exc)

try:
    sensor_analysis.variance([5.0])
except ValueError as exc:
    print("variance([5.0]) raised ValueError:", exc)

try:
    sensor_analysis.average("not a sequence")
except TypeError as exc:
    print("average('not a sequence') raised TypeError:", exc)

try:
    sensor_analysis.average([1.0, 2.0, "three"])
except TypeError as exc:
    print("average([1.0, 2.0, 'three']) raised TypeError:", exc)

single_reading = [100.0]
print("count_above single reading, no matches:", sensor_analysis.count_above(single_reading, 200.0))
print("range_value single reading (should be 0.0):", sensor_analysis.range_value(single_reading))
