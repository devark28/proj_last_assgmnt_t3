#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define READING_COUNT 8
#define ALERT_THRESHOLD 70.0

int alert_count = 0;

void generate_readings(double *readings, int count) {
    for (int i = 0; i < count; i++) {
        readings[i] = 40.0 + (rand() % 500) / 10.0;
    }
}

double compute_average(const double *readings, int count) {
    double sum = 0.0;
    for (int i = 0; i < count; i++) {
        sum += readings[i];
    }
    return sum / count;
}

void classify_readings(const double *readings, int count, double average) {
    for (int i = 0; i < count; i++) {
        if (readings[i] > ALERT_THRESHOLD) {
            alert_count++;
            printf("Reading %d: %.2f (ALERT, above %.1f)\n", i, readings[i], ALERT_THRESHOLD);
        } else if (readings[i] > average) {
            printf("Reading %d: %.2f (above average)\n", i, readings[i]);
        } else {
            printf("Reading %d: %.2f (normal)\n", i, readings[i]);
        }
    }
}

int main(void) {
    srand((unsigned int)time(NULL));

    double *readings = malloc(READING_COUNT * sizeof(double));
    if (readings == NULL) {
        fprintf(stderr, "failed to allocate readings buffer\n");
        return 1;
    }

    generate_readings(readings, READING_COUNT);
    double average = compute_average(readings, READING_COUNT);

    printf("Sensor batch average: %.2f\n", average);
    classify_readings(readings, READING_COUNT, average);
    printf("Total alerts raised: %d\n", alert_count);

    free(readings);
    return 0;
}
