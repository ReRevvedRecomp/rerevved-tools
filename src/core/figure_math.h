#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <optional>

namespace rerevved::tools::figure
{

// A 4 x 4 matrix of a column vector transform, in column major order: element (row, column) is at column * 4 + row.
// This is also glTF's order and the order of a GR2 inverse world transform, whose translation sits in cells 12 to 14.
using Matrix = std::array<double, 16>;

inline double& Cell(Matrix& m, int row, int column)
{
    return m[static_cast<std::size_t>(column * 4 + row)];
}

inline double Cell(const Matrix& m, int row, int column)
{
    return m[static_cast<std::size_t>(column * 4 + row)];
}

inline Matrix Identity()
{
    Matrix m{};
    for (int index = 0; index < 4; ++index)
    {
        Cell(m, index, index) = 1.0;
    }
    return m;
}

inline Matrix Multiply(const Matrix& a, const Matrix& b)
{
    Matrix result{};
    for (int row = 0; row < 4; ++row)
    {
        for (int column = 0; column < 4; ++column)
        {
            double sum = 0.0;
            for (int inner = 0; inner < 4; ++inner)
            {
                sum += Cell(a, row, inner) * Cell(b, inner, column);
            }
            Cell(result, row, column) = sum;
        }
    }
    return result;
}

// The inverse of an affine matrix whose last row is 0 0 0 1, or nothing when its linear part is singular.
inline std::optional<Matrix> InvertAffine(const Matrix& m)
{
    const double a = Cell(m, 0, 0), b = Cell(m, 0, 1), c = Cell(m, 0, 2);
    const double d = Cell(m, 1, 0), e = Cell(m, 1, 1), f = Cell(m, 1, 2);
    const double g = Cell(m, 2, 0), h = Cell(m, 2, 1), i = Cell(m, 2, 2);
    const double determinant = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!(std::abs(determinant) > 1e-18))
    {
        return std::nullopt;
    }
    const double inverse[3][3] = { { (e * i - f * h) / determinant, (c * h - b * i) / determinant, (b * f - c * e) / determinant },
                                   { (f * g - d * i) / determinant, (a * i - c * g) / determinant, (c * d - a * f) / determinant },
                                   { (d * h - e * g) / determinant, (b * g - a * h) / determinant, (a * e - b * d) / determinant } };
    Matrix       result{};
    for (int row = 0; row < 3; ++row)
    {
        for (int column = 0; column < 3; ++column)
        {
            Cell(result, row, column) = inverse[row][column];
        }
        Cell(result, row, 3) = -(inverse[row][0] * Cell(m, 0, 3) + inverse[row][1] * Cell(m, 1, 3) + inverse[row][2] * Cell(m, 2, 3));
    }
    Cell(result, 3, 3) = 1.0;
    return result;
}

inline Matrix Widen(const std::array<float, 16>& values)
{
    Matrix result{};
    for (std::size_t index = 0; index < 16; ++index)
    {
        result[index] = values[index];
    }
    return result;
}

} // namespace rerevved::tools::figure
