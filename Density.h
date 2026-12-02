#pragma once
#include <functional>
#include "Discretizer.h"

using DensityFunction = std::function<double(double x, double y, double z, double s)>;

// Rzuca std::runtime_error przy błędnym wzorze. Zwrócona funkcja rzuca,
// gdy h wyjdzie <= 0 albo NaN - inaczej GeneralFill zapętliłby się.
DensityFunction makeDensity(const DensitySpec& spec);

// Jak wyżej, ale wewnątrz brył z własnym h (ShapeSpec::zone) obowiązuje ich funkcja.
DensityFunction makeDensity(const DensitySpec& spec, const std::vector<ShapeSpec>& shapes);

// Bryła, dla której ZoneDensity ma sens.
bool supportsZone(ShapeKind kind);
