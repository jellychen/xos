/**
 * @file mat-vec.h
 * @brief Mat vec for halfedge mesh.
 */

#ifndef TS_SURFACE_MAT_VEC_H
#define TS_SURFACE_MAT_VEC_H

#include "base/require.h"
#include "require.h"
#include "exceptions.h"

namespace XOS::TS::Surface {

/*
 * \addtogroup core.
 */

/**
 * @brief Generic class for M \times N matrices.
 */
template <typename Scalar, int M, int N>
class Matrix {
public:

    /*
     * The scalar type of the matrix.
     */
    using value_type = Scalar;

    /**
     * @brief Return the number of rows of the matrix.
     * @return Computed int.
     */
    static constexpr int Rows() {
        return M;
    }

    /**
     * @brief Return the number of columns of the matrix.
     * @return Computed int.
     */
    static constexpr int Cols() {
        return N;
    }

    /**
     * @brief Return the size (rows*cols) of the matrix.
     * @return Current number of elements.
     */
    static constexpr int size() {
        return M * N;
    }

    /**
     * @brief Default constructor.
     */
    Matrix() = default;

    /**
     * @brief Construct with all entries initialized to Scalar s.
     * @param s Scalar value.
     */
    explicit Matrix(Scalar s) {
        for (int i = 0; i < size(); ++i) {
            data_[i] = s;
        }
    }

    /**
     * @brief Construct from row-wise initializer list of M*N entries.
     * @param values Values.
     */
    explicit Matrix(const std::initializer_list<Scalar>&& values) {
        assert(values.size() == M * N);
        int i = 0;
        for (Scalar v : values) {
            /*
             * Convert row-wise initializer list to column-wise matrix storage.
             */
            data_[M * (i % N) + i / N] = v;
            ++i;
        }
    }

    /**
     * @brief Constructor with N column vectors of dimension M.
     * @param columns Columns.
     */
    explicit Matrix(const std::initializer_list<Matrix<Scalar, M, 1>>&& columns) {
        assert(columns.size() == N);
        int j{};
        for (const Matrix<Scalar, M, 1>& v : columns) {
            for (int i = 0; i < M; ++i) {
                data_[M * j + i] = v[i];
            }
            ++j;
        }
    }

    /**
     * @brief Constructor for 2D vectors.
     * @param x X component.
     * @param y Y component.
     */
    explicit Matrix(Scalar x, Scalar y) {
        static_assert(M == 2 && N == 1, "only for 2D vectors");
        data_[0] = x;
        data_[1] = y;
    }

    /**
     * @brief Constructor for 3D vectors.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    explicit Matrix(Scalar x, Scalar y, Scalar z) {
        static_assert(M == 3 && N == 1, "only for 3D vectors");
        data_[0] = x;
        data_[1] = y;
        data_[2] = z;
    }

    /**
     * @brief Constructor for 4D vectors.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     * @param w Fourth component.
     */
    explicit Matrix(Scalar x, Scalar y, Scalar z, Scalar w) {
        static_assert(M == 4 && N == 1, "only for 4D vectors");
        data_[0] = x;
        data_[1] = y;
        data_[2] = z;
        data_[3] = w;
    }

    /**
     * @brief Constructor for 4D vectors.
     * @param xyz XYZ.
     * @param w Fourth component.
     */
    explicit Matrix(Matrix<Scalar, 3, 1> xyz, Scalar w) {
        static_assert(M == 4 && N == 1, "only for 4D vectors");
        data_[0] = xyz[0];
        data_[1] = xyz[1];
        data_[2] = xyz[2];
        data_[3] = w;
    }

    /**
     * @brief Construct 3x3 matrix from 3 column vectors.
     * @param c0 Matrix<scalar, 3, 1> used for this operation.
     * @param c1 Matrix<scalar, 3, 1> used for this operation.
     * @param c2 Matrix<scalar, 3, 1> used for this operation.
     */
    Matrix(Matrix<Scalar, 3, 1> c0, Matrix<Scalar, 3, 1> c1, Matrix<Scalar, 3, 1> c2) {
        static_assert(M == 3 && N == 3, "only for 3x3 matrices");
        (*this)(0, 0) = c0[0];
        (*this)(0, 1) = c1[0];
        (*this)(0, 2) = c2[0];
        (*this)(1, 0) = c0[1];
        (*this)(1, 1) = c1[1];
        (*this)(1, 2) = c2[1];
        (*this)(2, 0) = c0[2];
        (*this)(2, 1) = c1[2];
        (*this)(2, 2) = c2[2];
    }

    /**
     * @brief Construct 4x4 matrix from 4 column vectors.
     * @param c0 Matrix<scalar, 4, 1> used for this operation.
     * @param c1 Matrix<scalar, 4, 1> used for this operation.
     * @param c2 Matrix<scalar, 4, 1> used for this operation.
     * @param c3 Matrix<scalar, 4, 1> used for this operation.
     */
    Matrix(
        Matrix<Scalar, 4, 1> c0,
        Matrix<Scalar, 4, 1> c1,
        Matrix<Scalar, 4, 1> c2,
        Matrix<Scalar, 4, 1> c3) {
        static_assert(M == 4 && N == 4, "only for 4x4 matrices");
        (*this)(0, 0) = c0[0];
        (*this)(0, 1) = c1[0];
        (*this)(0, 2) = c2[0];
        (*this)(0, 3) = c3[0];
        (*this)(1, 0) = c0[1];
        (*this)(1, 1) = c1[1];
        (*this)(1, 2) = c2[1];
        (*this)(1, 3) = c3[1];
        (*this)(2, 0) = c0[2];
        (*this)(2, 1) = c1[2];
        (*this)(2, 2) = c2[2];
        (*this)(2, 3) = c3[2];
        (*this)(3, 0) = c0[3];
        (*this)(3, 1) = c1[3];
        (*this)(3, 2) = c2[3];
        (*this)(3, 3) = c3[3];
    }

    /**
     * @brief Construct 4x4 matrix from 16 (row-wise) entries.
     * @param m00 M00.
     * @param m01 M01.
     * @param m02 M02.
     * @param m03 M03.
     * @param m10 M10.
     * @param m11 M11.
     * @param m12 M12.
     * @param m13 M13.
     * @param m20 M20.
     * @param m21 M21.
     * @param m22 M22.
     * @param m23 M23.
     * @param m30 M30.
     * @param m31 M31.
     * @param m32 M32.
     * @param m33 M33.
     */
    Matrix(
        Scalar m00,
        Scalar m01,
        Scalar m02,
        Scalar m03,
        Scalar m10,
        Scalar m11,
        Scalar m12,
        Scalar m13,
        Scalar m20,
        Scalar m21,
        Scalar m22,
        Scalar m23,
        Scalar m30,
        Scalar m31,
        Scalar m32,
        Scalar m33) {
        static_assert(M == 4 && N == 4, "only for 4x4 matrices");
        (*this)(0, 0) = m00;
        (*this)(0, 1) = m01;
        (*this)(0, 2) = m02;
        (*this)(0, 3) = m03;
        (*this)(1, 0) = m10;
        (*this)(1, 1) = m11;
        (*this)(1, 2) = m12;
        (*this)(1, 3) = m13;
        (*this)(2, 0) = m20;
        (*this)(2, 1) = m21;
        (*this)(2, 2) = m22;
        (*this)(2, 3) = m23;
        (*this)(3, 0) = m30;
        (*this)(3, 1) = m31;
        (*this)(3, 2) = m32;
        (*this)(3, 3) = m33;
    }

    /**
     * @brief Construct from Eigen.
     * @param m Input matrix.
     */
    template <typename Derived>
    Matrix(const Eigen::MatrixBase<Derived>& m) {
        /*
         * Don't distinguish between row and column vectors.
         */
        if (m.rows() == 1 || m.cols() == 1) {
            assert(m.size() == size());
            for (int i = 0; i < size(); ++i) {
                (*this)[i] = m(i);
            }
        } else {
            assert(m.rows() == Rows() && m.cols() == Cols());
            for (int i = 0; i < Rows(); ++i) {
                for (int j = 0; j < Cols(); ++j) {
                    (*this)(i, j) = m(i, j);
                }
            }
        }
    }

    /**
     * @brief Copy constructor from other scalar type is also invoked for type-casting.
     * @param m Input matrix.
     */
    template <typename OtherScalarType>
    explicit Matrix(const Matrix<OtherScalarType, M, N>& m) {
        for (int i = 0; i < size(); ++i) {
            data_[i] = static_cast<Scalar>(m[i]);
        }
    }

    /**
     * @brief Assign from Eigen.
     * @param m Input matrix.
     * @return Reference to the updated instance.
     */
    template <typename Derived>
    Matrix<Scalar, M, N>& operator=(const Eigen::MatrixBase<Derived>& m) {
        /*
         * Don't distinguish between row and column vectors.
         */
        if (m.rows() == 1 || m.cols() == 1) {
            assert(m.size() == size());
            for (int i = 0; i < size(); ++i) {
                (*this)[i] = static_cast<Scalar>(m(i));
            }
        } else {
            assert(m.rows() == Rows() && m.cols() == Cols());
            for (int i = 0; i < Rows(); ++i) {
                for (int j = 0; j < Cols(); ++j) {
                    (*this)(i, j) = static_cast<Scalar>(m(i, j));
                }
            }
        }

        return *this;
    }

    /**
     * @brief Converts the stored components to a matrix<other scalar, m, n>.
     * @return Converted value with independent storage.
     */
    template <typename OtherScalar>
    operator Eigen::Matrix<OtherScalar, M, N>() const {
        Eigen::Matrix<OtherScalar, M, N> m;
        for (int i = 0; i < Rows(); ++i) {
            for (int j = 0; j < Cols(); ++j) {
                m(i, j) = static_cast<OtherScalar>((*this)(i, j));
            }
        }

        return m;
    }

    /**
     * @brief Return identity matrix (only for square matrices, N==M).
     * @return Identity.
     */
    static Matrix<Scalar, M, N> Identity();

    /**
     * @brief Access entry at row i and column j.
     * @param i Zero-based row index.
     * @param j Zero-based column index.
     * @return Reference to the updated value.
     */
    Scalar& operator()(unsigned int i, unsigned int j) {
        assert(i < M && j < N);
        return data_[M * j + i];
    }

    /**
     * @brief Const-access entry at row i and column j.
     * @param i Zero-based row index.
     * @param j Zero-based column index.
     * @return Reference to the updated value.
     */
    const Scalar& operator()(unsigned int i, unsigned int j) const {
        assert(i < M && j < N);
        return data_[M * j + i];
    }

    /**
     * @brief Access i'th entry (use for vectors).
     * @param i Zero-based row index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    Scalar& operator[](unsigned int i) {
        assert(i < M * N);
        return data_[i];
    }

    /**
     * @brief Const-access i'th entry (use for vectors).
     * @param i Zero-based row index.
     * @return Value at the specified index.
     */
    Scalar operator[](unsigned int i) const {
        assert(i < M * N);
        return data_[i];
    }

    /**
     * @brief Const-access as scalar array.
     * @return Borrowed data pointer invalidated by reallocation or destruction.
     */
    const Scalar* data() const {
        return data_.data();
    }

    /**
     * @brief Access as scalar array.
     * @return Borrowed data pointer invalidated by reallocation or destruction.
     */
    Scalar* data() {
        return data_.data();
    }

    /**
     * @brief Normalize matrix/vector by dividing through Frobenius/Euclidean norm.
     */
    void Normalize() {
        Scalar n = Norm(*this);
        n        = (n > std::numeric_limits<Scalar>::min()) ? Scalar(1.0) / n : Scalar(0.0);
        *this *= n;
    }

    /**
     * @brief Divide matrix by scalar.
     * @param s Scalar value.
     * @return Reference to the updated value.
     */
    Matrix<Scalar, M, N>& operator/=(const Scalar s) {
        for (int i = 0; i < size(); ++i) {
            data_[i] /= s;
        }

        return *this;
    }

    /**
     * @brief Multiply matrix by scalar.
     * @param s Scalar value.
     * @return Reference to the updated value.
     */
    Matrix<Scalar, M, N>& operator*=(const Scalar s) {
        for (int i = 0; i < size(); ++i) {
            data_[i] *= s;
        }

        return *this;
    }

    /**
     * @brief Add other matrix to this matrix.
     * @param m Input matrix.
     * @return Reference to the updated value.
     */
    Matrix<Scalar, M, N>& operator+=(const Matrix<Scalar, M, N>& m) {
        for (int i = 0; i < size(); ++i) {
            data_[i] += m.data_[i];
        }

        return *this;
    }

    /**
     * @brief Subtract other matrix from this matrix.
     * @param m Input matrix.
     * @return Reference to the updated value.
     */
    Matrix<Scalar, M, N>& operator-=(const Matrix<Scalar, M, N>& m) {
        for (int i = 0; i < size(); ++i) {
            data_[i] -= m.data_[i];
        }

        return *this;
    }

    /**
     * @brief Component-wise comparison.
     * @param other Value to compare with this instance.
     * @return True if the compared values are equal.
     */
    bool operator==(const Matrix<Scalar, M, N>& other) const {
        for (int i = 0; i < size(); ++i) {
            if (!XOS::TS::Base::Equal(data_[i], other.data_[i])) {
                return false;
            }
        }

        return true;
    }

    /**
     * @brief Component-wise comparison.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const Matrix<Scalar, M, N>& other) const {
        for (int i = 0; i < size(); ++i) {
            if (!XOS::TS::Base::Equal(data_[i], other.data_[i])) {
                return true;
            }
        }

        return false;
    }

private:

    /**
     * @brief Backing storage for the current instance.
     */
    std::array<Scalar, N * M> data_;
};

/*
 * Template specialization for Vector as Nx1 matrix.
 */
template <typename Scalar, int M>
using Vector = Matrix<Scalar, M, 1>;

/*
 * Template specialization for 4x4 matrices.
 */
template <typename Scalar>
using Mat4 = Matrix<Scalar, 4, 4>;

/*
 * Template specialization for 3x3 matrices.
 */
template <typename Scalar>
using Mat3 = Matrix<Scalar, 3, 3>;

/*
 * Template specialization for 2x2 matrices.
 */
template <typename Scalar>
using Mat2 = Matrix<Scalar, 2, 2>;

/*
 * Template specialization for a vector of two float values.
 */
using vec2 = Vector<float, 2>;

/*
 * Template specialization for a vector of two double values.
 */
using dvec2 = Vector<double, 2>;

/*
 * Template specialization for a vector of two bool values.
 */
using bvec2 = Vector<bool, 2>;

/*
 * Template specialization for a vector of two int values.
 */
using ivec2 = Vector<int, 2>;

/*
 * Template specialization for a vector of two unsigned int values.
 */
using uvec2 = Vector<unsigned int, 2>;

/*
 * Template specialization for a vector of three float values.
 */
using vec3 = Vector<float, 3>;

/*
 * Template specialization for a vector of three double values.
 */
using dvec3 = Vector<double, 3>;

/*
 * Template specialization for a vector of three bool values.
 */
using bvec3 = Vector<bool, 3>;

/*
 * Template specialization for a vector of three int values.
 */
using ivec3 = Vector<int, 3>;

/*
 * Template specialization for a vector of three unsigned int values.
 */
using uvec3 = Vector<unsigned int, 3>;

/*
 * Template specialization for a vector of four float values.
 */
using vec4 = Vector<float, 4>;

/*
 * Template specialization for a vector of four double values.
 */
using dvec4 = Vector<double, 4>;

/*
 * Template specialization for a vector of four bool values.
 */
using bvec4 = Vector<bool, 4>;

/*
 * Template specialization for a vector of four int values.
 */
using ivec4 = Vector<int, 4>;

/*
 * Template specialization for a vector of four unsigned int values.
 */
using uvec4 = Vector<unsigned int, 4>;

/*
 * Template specialization for a 2x2 matrix of float values.
 */
using mat2 = Mat2<float>;

/*
 * Template specialization for a 2x2 matrix of double values.
 */
using dmat2 = Mat2<double>;

/*
 * Template specialization for a 3x3 matrix of float values.
 */
using mat3 = Mat3<float>;

/*
 * Template specialization for a 3x3 matrix of double values.
 */
using dmat3 = Mat3<double>;

/*
 * Template specialization for a 4x4 matrix of float values.
 */
using mat4 = Mat4<float>;

/*
 * Template specialization for a 4x4 matrix of double values.
 */
using dmat4 = Mat4<double>;

/**
 * @brief Output a matrix by printing its space-separated components.
 * @param os Destination stream.
 * @param m Input matrix.
 * @return The same stream for chained operations.
 */
template <typename Scalar, int M, int N>
std::ostream& operator<<(std::ostream& os, const Matrix<Scalar, M, N>& m) {
    for (int i = 0; i < M; ++i) {
        for (int j = 0; j < N; ++j) {
            os << m(i, j) << " ";
        }
        os << '\n';
    }

    return os;
}

/**
 * @brief Matrix-matrix multiplication.
 * @param m1 Matrix<scalar, m, k> used for this operation.
 * @param m2 Matrix<scalar, k, n> used for this operation.
 * @return Value produced by the operation.
 */
template <typename Scalar, int M, int N, int K>
Matrix<Scalar, M, N> operator*(const Matrix<Scalar, M, K>& m1, const Matrix<Scalar, K, N>& m2) {
    Matrix<Scalar, M, N> m;

    for (int i = 0; i < M; ++i) {
        for (int j = 0; j < N; ++j) {
            m(i, j) = Scalar(0);
            for (int k = 0; k < K; ++k) {
                m(i, j) += m1(i, k) * m2(k, j);
            }
        }
    }

    return m;
}

/**
 * @brief Component-wise multiplication.
 * @param m1 Matrix<scalar, m, n> used for this operation.
 * @param m2 Matrix<scalar, m, n> used for this operation.
 * @return Cmult.
 */
template <typename Scalar, int M, int N>
Matrix<Scalar, M, N> Cmult(const Matrix<Scalar, M, N>& m1, const Matrix<Scalar, M, N>& m2) {
    Matrix<Scalar, M, N> m;

    for (int i = 0; i < M; ++i) {
        for (int j = 0; j < N; ++j) {
            m(i, j) = m1(i, j) * m2(i, j);
        }
    }

    return m;
}

/**
 * @brief Transpose MxN matrix to NxM matrix.
 * @param m Input matrix.
 * @return Transpose.
 */
template <typename Scalar, int M, int N>
Matrix<Scalar, N, M> Transpose(const Matrix<Scalar, M, N>& m) {
    Matrix<Scalar, N, M> result;

    for (int j = 0; j < M; ++j) {
        for (int i = 0; i < N; ++i) {
            result(i, j) = m(j, i);
        }
    }

    return result;
}

/**
 * @brief Identity matrix (work only for square matrices).
 * @return Identity.
 */
template <typename Scalar, int M, int N>
Matrix<Scalar, M, N> Matrix<Scalar, M, N>::Identity() {
    static_assert(M == N, "only for square matrices");

    Matrix<Scalar, M, M> m;

    for (int j = 0; j < M; ++j) {
        for (int i = 0; i < M; ++i) {
            m(i, j) = 0.0;
        }
    }

    for (int i = 0; i < M; ++i) {
        m(i, i) = 1.0;
    }

    return m;
}

/**
 * @brief Matrix addition: m1 + m2.
 * @param m1 Matrix<scalar, m, n> used for this operation.
 * @param m2 Matrix<scalar, m, n> used for this operation.
 * @return Value produced by the operation.
 */
template <typename Scalar, int M, int N>
Matrix<Scalar, M, N> operator+(const Matrix<Scalar, M, N>& m1, const Matrix<Scalar, M, N>& m2) {
    return Matrix<Scalar, M, N>(m1) += m2;
}

/**
 * @brief Matrix subtraction: m1 - m2.
 * @param m1 Matrix<scalar, m, n> used for this operation.
 * @param m2 Matrix<scalar, m, n> used for this operation.
 * @return Value produced by the operation.
 */
template <typename Scalar, int M, int N>
Matrix<Scalar, M, N> operator-(const Matrix<Scalar, M, N>& m1, const Matrix<Scalar, M, N>& m2) {
    return Matrix<Scalar, M, N>(m1) -= m2;
}

/**
 * @brief Matrix negation: -m.
 * @param m Input matrix.
 * @return Value produced by the operation.
 */
template <typename Scalar, int M, int N>
Matrix<Scalar, M, N> operator-(const Matrix<Scalar, M, N>& m) {
    Matrix<Scalar, M, N> result;
    for (int i = 0; i < result.size(); ++i) {
        result[i] = -m[i];
    }

    return result;
}

/**
 * @brief Scalar multiplication of matrix: s*m.
 * @param s Scalar or source value.
 * @param m Input matrix.
 * @return Value produced by the operation.
 */
template <typename Scalar, typename Scalar2, int M, int N>
Matrix<Scalar, M, N> operator*(const Scalar2 s, const Matrix<Scalar, M, N>& m) {
    return Matrix<Scalar, M, N>(m) *= static_cast<Scalar>(s);
}

/**
 * @brief Scalar multiplication of matrix: m*s.
 * @param m Input matrix.
 * @param s Scalar or source value.
 * @return Value produced by the operation.
 */
template <typename Scalar, typename Scalar2, int M, int N>
Matrix<Scalar, M, N> operator*(const Matrix<Scalar, M, N>& m, const Scalar2 s) {
    return Matrix<Scalar, M, N>(m) *= static_cast<Scalar>(s);
}

/**
 * @brief Divide matrix by scalar: m/s.
 * @param m Input matrix.
 * @param s Scalar or source value.
 * @return Value produced by the operation.
 */
template <typename Scalar, typename Scalar2, int M, int N>
Matrix<Scalar, M, N> operator/(const Matrix<Scalar, M, N>& m, const Scalar2 s) {
    return Matrix<Scalar, M, N>(m) /= s;
}

/**
 * @brief Compute the Frobenius norm of a matrix (or Euclidean norm of a vector).
 * @param m Input matrix.
 * @return Euclidean norm.
 */
template <typename Scalar, int M, int N>
Scalar Norm(const Matrix<Scalar, M, N>& m) {
    return sqrt(Sqrnorm(m));
}

/**
 * @brief Compute the squared Frobenius norm of a matrix (or squared Euclidean norm of a vector).
 * @param m Input matrix.
 * @return Squared Euclidean norm.
 */
template <typename Scalar, int M, int N>
Scalar Sqrnorm(const Matrix<Scalar, M, N>& m) {
    Scalar s(0.0);
    for (int i = 0; i < m.size(); ++i) {
        s += m[i] * m[i];
    }

    return s;
}

/**
 * @brief Return a normalized copy of a matrix or a vector.
 * @param m Input matrix.
 * @return Normalize.
 */
template <typename Scalar, int M, int N>
Matrix<Scalar, M, N> Normalize(const Matrix<Scalar, M, N>& m) {
    Scalar n = Norm(m);
    n        = (n > std::numeric_limits<Scalar>::min()) ? Scalar(1.0) / n : Scalar(0.0);
    return m * n;
}

/**
 * @brief Return component-wise minimum.
 * @param m1 Matrix<scalar, m, n> used for this operation.
 * @param m2 Matrix<scalar, m, n> used for this operation.
 * @return Computed value.
 */
template <typename Scalar, int M, int N>
Matrix<Scalar, M, N> Min(const Matrix<Scalar, M, N>& m1, const Matrix<Scalar, M, N>& m2) {
    Matrix<Scalar, M, N> result;
    for (int i = 0; i < result.size(); ++i) {
        result[i] = std::min(m1[i], m2[i]);
    }

    return result;
}

/**
 * @brief Return component-wise maximum.
 * @param m1 Matrix<scalar, m, n> used for this operation.
 * @param m2 Matrix<scalar, m, n> used for this operation.
 * @return Computed value.
 */
template <typename Scalar, int M, int N>
Matrix<Scalar, M, N> Max(const Matrix<Scalar, M, N>& m1, const Matrix<Scalar, M, N>& m2) {
    Matrix<Scalar, M, N> result;
    for (int i = 0; i < result.size(); ++i) {
        result[i] = std::max(m1[i], m2[i]);
    }

    return result;
}

/**
 * @brief OpenGL viewport matrix with parameters left, bottom, width, height.
 * @param l Length in model units.
 * @param b Second operand.
 * @param w Fourth component.
 * @param h Height or step length.
 * @return Viewport matrix.
 */
template <typename Scalar>
Mat4<Scalar> ViewportMatrix(Scalar l, Scalar b, Scalar w, Scalar h) {
    Mat4<Scalar> m(Scalar(0));

    m(0, 0) = 0.5 * w;
    m(0, 3) = 0.5 * w + l;
    m(1, 1) = 0.5 * h;
    m(1, 3) = 0.5 * h + b;
    m(2, 2) = 0.5;
    m(2, 3) = 0.5;
    m(3, 3) = 1.0f;

    return m;
}

/**
 * @brief Inverse of OpenGL viewport matrix with parameters left, bottom, width, height \sa
 * viewport_matrix.
 * @param l Length in model units.
 * @param b Second operand.
 * @param w Fourth component.
 * @param h Height or step length.
 * @return Inverse viewport matrix.
 */
template <typename Scalar>
Mat4<Scalar> InverseViewportMatrix(Scalar l, Scalar b, Scalar w, Scalar h) {
    Mat4<Scalar> m(Scalar(0));

    m(0, 0) = 2.0 / w;
    m(0, 3) = -1.0 - (l + l) / w;
    m(1, 1) = 2.0 / h;
    m(1, 3) = -1.0 - (b + b) / h;
    m(2, 2) = 2.0;
    m(2, 3) = -1.0;
    m(3, 3) = 1.0f;

    return m;
}

/**
 * @brief OpenGL frustum matrix with parameters left, right, bottom, top, near, far.
 * @param l Length in model units.
 * @param r Radius in model units.
 * @param b Second operand.
 * @param t Interpolation or ray parameter.
 * @param n Number of elements.
 * @param f Face index.
 * @return Frustum matrix.
 */
template <typename Scalar>
Mat4<Scalar> FrustumMatrix(Scalar l, Scalar r, Scalar b, Scalar t, Scalar n, Scalar f) {
    Mat4<Scalar> m(Scalar(0));

    m(0, 0) = (n + n) / (r - l);
    m(0, 2) = (r + l) / (r - l);
    m(1, 1) = (n + n) / (t - b);
    m(1, 2) = (t + b) / (t - b);
    m(2, 2) = -(f + n) / (f - n);
    m(2, 3) = -f * (n + n) / (f - n);
    m(3, 2) = -1.0f;

    return m;
}

/**
 * @brief Inverse of OpenGL frustum matrix with parameters left, right, bottom, top, near, far \sa
 * frustum_matrix.
 * @param l Length in model units.
 * @param r Radius in model units.
 * @param b Second operand.
 * @param t Interpolation or ray parameter.
 * @param n Number of elements.
 * @param f Face index.
 * @return Inverse frustum matrix.
 */
template <typename Scalar>
Mat4<Scalar> InverseFrustumMatrix(Scalar l, Scalar r, Scalar b, Scalar t, Scalar n, Scalar f) {
    Mat4<Scalar> m(Scalar(0));

    const Scalar nn = n + n;

    m(0, 0) = (r - l) / nn;
    m(0, 3) = (r + l) / nn;
    m(1, 1) = (t - b) / nn;
    m(1, 3) = (t + b) / nn;
    m(2, 3) = -1.0;
    m(3, 2) = (n - f) / (nn * f);
    m(3, 3) = (n + f) / (nn * f);

    return m;
}

/**
 * @brief OpenGL perspective matrix with parameters field of view in y-direction, aspect ratio, and
 * distance of near and far planes.
 * @param fovy Fovy.
 * @param aspect Aspect.
 * @param zNear Z near.
 * @param zFar Z far.
 * @return Perspective matrix.
 */
template <typename Scalar>
Mat4<Scalar> PerspectiveMatrix(Scalar fovy, Scalar aspect, Scalar zNear, Scalar zFar) {
    Scalar t = Scalar(zNear) * tan(fovy * Scalar(M_PI / 360.0));
    Scalar b = -t;
    Scalar l = b * aspect;
    Scalar r = t * aspect;

    return FrustumMatrix(l, r, b, t, Scalar(zNear), Scalar(zFar));
}

/**
 * @brief Inverse of perspective matrix \sa perspective_matrix.
 * @param fovy Fovy.
 * @param aspect Aspect.
 * @param zNear Z near.
 * @param zFar Z far.
 * @return Inverse perspective matrix.
 */
template <typename Scalar>
Mat4<Scalar> InversePerspectiveMatrix(Scalar fovy, Scalar aspect, Scalar zNear, Scalar zFar) {
    Scalar t = zNear * tan(fovy * Scalar(M_PI / 360.0));
    Scalar b = -t;
    Scalar l = b * aspect;
    Scalar r = t * aspect;

    return InverseFrustumMatrix(l, r, b, t, zNear, zFar);
}

/**
 * @brief OpenGL orthogonal projection matrix with parameters left, right, bottom, top, near, far.
 * @param left Left.
 * @param right Right.
 * @param bottom Bottom.
 * @param top Top.
 * @param zNear Z near.
 * @param zFar Z far.
 * @return Ortho matrix.
 */
template <typename Scalar>
Mat4<Scalar> OrthoMatrix(
    Scalar left,
    Scalar right,
    Scalar bottom,
    Scalar top,
    Scalar zNear = -1,
    Scalar zFar  = 1) {
    Mat4<Scalar> m(0.0);

    m(0, 0) = Scalar(2) / (right - left);
    m(1, 1) = Scalar(2) / (top - bottom);
    m(2, 2) = -Scalar(2) / (zFar - zNear);
    m(0, 3) = -(right + left) / (right - left);
    m(1, 3) = -(top + bottom) / (top - bottom);
    m(2, 3) = -(zFar + zNear) / (zFar - zNear);
    m(3, 3) = Scalar(1);

    return m;
}

/**
 * @brief OpenGL look-at camera matrix with parameters eye position, scene center, up-direction.
 * @param eye Eye.
 * @param center Center in model coordinates.
 * @param up Vector<scalar, 3> used for this operation.
 * @return Look at matrix.
 */
template <typename Scalar>
Mat4<Scalar> LookAtMatrix(
    const Vector<Scalar, 3>& eye,
    const Vector<Scalar, 3>& center,
    const Vector<Scalar, 3>& up) {
    Vector<Scalar, 3> z = Normalize(eye - center);
    Vector<Scalar, 3> x = Normalize(Cross(up, z));
    Vector<Scalar, 3> y = Normalize(Cross(z, x));

    Mat4<Scalar> m;
    m(0, 0) = x[0];
    m(0, 1) = x[1];
    m(0, 2) = x[2];
    m(0, 3) = -Dot(x, eye);
    m(1, 0) = y[0];
    m(1, 1) = y[1];
    m(1, 2) = y[2];
    m(1, 3) = -Dot(y, eye);
    m(2, 0) = z[0];
    m(2, 1) = z[1];
    m(2, 2) = z[2];
    m(2, 3) = -Dot(z, eye);
    m(3, 0) = 0.0;
    m(3, 1) = 0.0;
    m(3, 2) = 0.0;
    m(3, 3) = 1.0;

    return m;
}

/**
 * @brief OpenGL matrix for translation by vector t.
 * @param t Interpolation or ray parameter.
 * @return Translation matrix.
 */
template <typename Scalar>
Mat4<Scalar> TranslationMatrix(const Vector<Scalar, 3>& t) {
    Mat4<Scalar> m(Scalar(0));
    m(0, 0) = m(1, 1) = m(2, 2) = m(3, 3) = 1.0f;
    m(0, 3)                               = t[0];
    m(1, 3)                               = t[1];
    m(2, 3)                               = t[2];

    return m;
}

/**
 * @brief OpenGL matrix for scaling x/y/z by s.
 * @param s Scalar value.
 * @return Scaling matrix.
 */
template <typename Scalar>
Mat4<Scalar> ScalingMatrix(const Scalar s) {
    Mat4<Scalar> m(Scalar(0));
    m(0, 0) = m(1, 1) = m(2, 2) = s;
    m(3, 3)                     = 1.0f;

    return m;
}

/**
 * @brief OpenGL matrix for scaling x/y/z by the components of s.
 * @param s Scalar or source value.
 * @return Scaling matrix.
 */
template <typename Scalar>
Mat4<Scalar> ScalingMatrix(const Vector<Scalar, 3>& s) {
    Mat4<Scalar> m(Scalar(0));
    m(0, 0) = s[0];
    m(1, 1) = s[1];
    m(2, 2) = s[2];
    m(3, 3) = 1.0f;

    return m;
}

/**
 * @brief OpenGL matrix for rotation around x-axis by given angle (in degrees).
 * @param angle Rotation or opening angle in radians.
 * @return Rotation matrix x.
 */
template <typename Scalar>
Mat4<Scalar> RotationMatrixX(Scalar angle) {
    Scalar ca = cos(angle * Scalar(M_PI / 180.0));
    Scalar sa = sin(angle * Scalar(M_PI / 180.0));

    Mat4<Scalar> m(0.0);
    m(0, 0) = 1.0;
    m(1, 1) = ca;
    m(1, 2) = -sa;
    m(2, 2) = ca;
    m(2, 1) = sa;
    m(3, 3) = 1.0;

    return m;
}

/**
 * @brief OpenGL matrix for rotation around y-axis by given angle (in degrees).
 * @param angle Rotation or opening angle in radians.
 * @return Rotation matrix y.
 */
template <typename Scalar>
Mat4<Scalar> RotationMatrixY(Scalar angle) {
    Scalar ca = cos(angle * Scalar(M_PI / 180.0));
    Scalar sa = sin(angle * Scalar(M_PI / 180.0));

    Mat4<Scalar> m(0.0);
    m(0, 0) = ca;
    m(0, 2) = sa;
    m(1, 1) = 1.0;
    m(2, 0) = -sa;
    m(2, 2) = ca;
    m(3, 3) = 1.0;

    return m;
}

/**
 * @brief OpenGL matrix for rotation around z-axis by given angle (in degrees).
 * @param angle Rotation or opening angle in radians.
 * @return Rotation matrix z.
 */
template <typename Scalar>
Mat4<Scalar> RotationMatrixZ(Scalar angle) {
    Scalar ca = cos(angle * Scalar(M_PI / 180.0));
    Scalar sa = sin(angle * Scalar(M_PI / 180.0));

    Mat4<Scalar> m(0.0);
    m(0, 0) = ca;
    m(0, 1) = -sa;
    m(1, 0) = sa;
    m(1, 1) = ca;
    m(2, 2) = 1.0;
    m(3, 3) = 1.0;

    return m;
}

/**
 * @brief OpenGL matrix for rotation around given axis by given angle (in degrees).
 * @param axis Axis used for the operation.
 * @param angle Rotation or opening angle in radians.
 * @return Rotation matrix.
 */
template <typename Scalar>
Mat4<Scalar> RotationMatrix(const Vector<Scalar, 3>& axis, Scalar angle) {
    Mat4<Scalar>      m(Scalar(0));
    Scalar            a     = angle * Scalar(M_PI / 180.0f);
    Scalar            c     = cosf(a);
    Scalar            s     = sinf(a);
    Scalar            oneMC = Scalar(1) - c;
    Vector<Scalar, 3> ax    = Normalize(axis);

    m(0, 0) = ax[0] * ax[0] * oneMC + c;
    m(0, 1) = ax[0] * ax[1] * oneMC - ax[2] * s;
    m(0, 2) = ax[0] * ax[2] * oneMC + ax[1] * s;

    m(1, 0) = ax[1] * ax[0] * oneMC + ax[2] * s;
    m(1, 1) = ax[1] * ax[1] * oneMC + c;
    m(1, 2) = ax[1] * ax[2] * oneMC - ax[0] * s;

    m(2, 0) = ax[2] * ax[0] * oneMC - ax[1] * s;
    m(2, 1) = ax[2] * ax[1] * oneMC + ax[0] * s;
    m(2, 2) = ax[2] * ax[2] * oneMC + c;

    m(3, 3) = 1.0f;

    return m;
}

/**
 * @brief OpenGL matrix for rotation specified by unit quaternion.
 * @param quat Quat.
 * @return Rotation matrix.
 */
template <typename Scalar>
Mat4<Scalar> RotationMatrix(const Vector<Scalar, 4>& quat) {
    Mat4<Scalar> m(0.0f);
    Scalar       s1(1);
    Scalar       s2(2);

    m(0, 0) = s1 - s2 * quat[1] * quat[1] - s2 * quat[2] * quat[2];
    m(1, 0) = s2 * quat[0] * quat[1] + s2 * quat[3] * quat[2];
    m(2, 0) = s2 * quat[0] * quat[2] - s2 * quat[3] * quat[1];

    m(0, 1) = s2 * quat[0] * quat[1] - s2 * quat[3] * quat[2];
    m(1, 1) = s1 - s2 * quat[0] * quat[0] - s2 * quat[2] * quat[2];
    m(2, 1) = s2 * quat[1] * quat[2] + s2 * quat[3] * quat[0];

    m(0, 2) = s2 * quat[0] * quat[2] + s2 * quat[3] * quat[1];
    m(1, 2) = s2 * quat[1] * quat[2] - s2 * quat[3] * quat[0];
    m(2, 2) = s1 - s2 * quat[0] * quat[0] - s2 * quat[1] * quat[1];

    m(3, 3) = 1.0f;

    return m;
}

/**
 * @brief Return upper 3x3 matrix from given 4x4 matrix, corresponding to the linear part of an
 * affine transformation.
 * @param m Mat4<scalar> used for this operation.
 * @return Linear part.
 */
template <typename Scalar>
Mat3<Scalar> LinearPart(const Mat4<Scalar>& m) {
    Mat3<Scalar> result;
    for (int j = 0; j < 3; ++j) {
        for (int i = 0; i < 3; ++i) {
            result(i, j) = m(i, j);
        }
    }

    return result;
}

/**
 * @brief Projective transformation of 3D vector v by a 4x4 matrix m: add 1 as 4th component of v,
 * multiply m*v, divide by 4th component.
 * @param m Mat4<scalar> used for this operation.
 * @param v Vector in the active coordinate frame.
 * @return Projective transform.
 */
template <typename Scalar>
Vector<Scalar, 3> ProjectiveTransform(const Mat4<Scalar>& m, const Vector<Scalar, 3>& v) {
    const Scalar x = m(0, 0) * v[0] + m(0, 1) * v[1] + m(0, 2) * v[2] + m(0, 3);
    const Scalar y = m(1, 0) * v[0] + m(1, 1) * v[1] + m(1, 2) * v[2] + m(1, 3);
    const Scalar z = m(2, 0) * v[0] + m(2, 1) * v[1] + m(2, 2) * v[2] + m(2, 3);
    const Scalar w = m(3, 0) * v[0] + m(3, 1) * v[1] + m(3, 2) * v[2] + m(3, 3);
    return Vector<Scalar, 3>(x / w, y / w, z / w);
}

/**
 * @brief Affine transformation of 3D vector v by a 4x4 matrix m: add 1 as 4th component of v,
 * multiply m*v, do NOT divide by 4th component.
 * @param m Mat4<scalar> used for this operation.
 * @param v Vector in the active coordinate frame.
 * @return Affine transform.
 */
template <typename Scalar>
Vector<Scalar, 3> AffineTransform(const Mat4<Scalar>& m, const Vector<Scalar, 3>& v) {
    const Scalar x = m(0, 0) * v[0] + m(0, 1) * v[1] + m(0, 2) * v[2] + m(0, 3);
    const Scalar y = m(1, 0) * v[0] + m(1, 1) * v[1] + m(1, 2) * v[2] + m(1, 3);
    const Scalar z = m(2, 0) * v[0] + m(2, 1) * v[1] + m(2, 2) * v[2] + m(2, 3);
    return Vector<Scalar, 3>(x, y, z);
}

/**
 * @brief Linear transformation of 3D vector v by a 4x4 matrix m: transform vector by upper-left
 * 3x3 submatrix of m.
 * @param m Mat4<scalar> used for this operation.
 * @param v Vector in the active coordinate frame.
 * @return Linear transform.
 */
template <typename Scalar>
Vector<Scalar, 3> LinearTransform(const Mat4<Scalar>& m, const Vector<Scalar, 3>& v) {
    const Scalar x = m(0, 0) * v[0] + m(0, 1) * v[1] + m(0, 2) * v[2];
    const Scalar y = m(1, 0) * v[0] + m(1, 1) * v[1] + m(1, 2) * v[2];
    const Scalar z = m(2, 0) * v[0] + m(2, 1) * v[1] + m(2, 2) * v[2];
    return Vector<Scalar, 3>(x, y, z);
}

/**
 * @brief Return the inverse of a 4x4 matrix.
 * @param m Mat4<scalar> used for this operation.
 * @return Inverse of the input matrix.
 */
template <typename Scalar>
Mat4<Scalar> Inverse(const Mat4<Scalar>& m) {
    Scalar coef00 = m(2, 2) * m(3, 3) - m(2, 3) * m(3, 2);
    Scalar coef02 = m(2, 1) * m(3, 3) - m(2, 3) * m(3, 1);
    Scalar coef03 = m(2, 1) * m(3, 2) - m(2, 2) * m(3, 1);

    Scalar coef04 = m(1, 2) * m(3, 3) - m(1, 3) * m(3, 2);
    Scalar coef06 = m(1, 1) * m(3, 3) - m(1, 3) * m(3, 1);
    Scalar coef07 = m(1, 1) * m(3, 2) - m(1, 2) * m(3, 1);

    Scalar coef08 = m(1, 2) * m(2, 3) - m(1, 3) * m(2, 2);
    Scalar coef10 = m(1, 1) * m(2, 3) - m(1, 3) * m(2, 1);
    Scalar coef11 = m(1, 1) * m(2, 2) - m(1, 2) * m(2, 1);

    Scalar coef12 = m(0, 2) * m(3, 3) - m(0, 3) * m(3, 2);
    Scalar coef14 = m(0, 1) * m(3, 3) - m(0, 3) * m(3, 1);
    Scalar coef15 = m(0, 1) * m(3, 2) - m(0, 2) * m(3, 1);

    Scalar coef16 = m(0, 2) * m(2, 3) - m(0, 3) * m(2, 2);
    Scalar coef18 = m(0, 1) * m(2, 3) - m(0, 3) * m(2, 1);
    Scalar coef19 = m(0, 1) * m(2, 2) - m(0, 2) * m(2, 1);

    Scalar coef20 = m(0, 2) * m(1, 3) - m(0, 3) * m(1, 2);
    Scalar coef22 = m(0, 1) * m(1, 3) - m(0, 3) * m(1, 1);
    Scalar coef23 = m(0, 1) * m(1, 2) - m(0, 2) * m(1, 1);

    Vector<Scalar, 4> const signA(+1, -1, +1, -1);
    Vector<Scalar, 4> const signB(-1, +1, -1, +1);

    Vector<Scalar, 4> fac0(coef00, coef00, coef02, coef03);
    Vector<Scalar, 4> fac1(coef04, coef04, coef06, coef07);
    Vector<Scalar, 4> fac2(coef08, coef08, coef10, coef11);
    Vector<Scalar, 4> fac3(coef12, coef12, coef14, coef15);
    Vector<Scalar, 4> fac4(coef16, coef16, coef18, coef19);
    Vector<Scalar, 4> fac5(coef20, coef20, coef22, coef23);

    Vector<Scalar, 4> vec0(m(0, 1), m(0, 0), m(0, 0), m(0, 0));
    Vector<Scalar, 4> vec1(m(1, 1), m(1, 0), m(1, 0), m(1, 0));
    Vector<Scalar, 4> vec2(m(2, 1), m(2, 0), m(2, 0), m(2, 0));
    Vector<Scalar, 4> vec3(m(3, 1), m(3, 0), m(3, 0), m(3, 0));

    Vector<Scalar, 4> inv0 =
        Cmult(signA, (Cmult(vec1, fac0) - Cmult(vec2, fac1) + Cmult(vec3, fac2)));
    Vector<Scalar, 4> inv1 =
        Cmult(signB, (Cmult(vec0, fac0) - Cmult(vec2, fac3) + Cmult(vec3, fac4)));
    Vector<Scalar, 4> inv2 =
        Cmult(signA, (Cmult(vec0, fac1) - Cmult(vec1, fac3) + Cmult(vec3, fac5)));
    Vector<Scalar, 4> inv3 =
        Cmult(signB, (Cmult(vec0, fac2) - Cmult(vec1, fac4) + Cmult(vec2, fac5)));

    Mat4<Scalar> inverse(inv0, inv1, inv2, inv3);

    Vector<Scalar, 4> row0(inverse(0, 0), inverse(1, 0), inverse(2, 0), inverse(3, 0));
    Vector<Scalar, 4> col0(m(0, 0), m(0, 1), m(0, 2), m(0, 3));

    Scalar determinant = Dot(col0, row0);

    inverse /= determinant;

    return inverse;
}

/**
 * @brief Return determinant of 3x3 matrix.
 * @param m Mat3<scalar> used for this operation.
 * @return Signed determinant.
 */
template <typename Scalar>
Scalar Determinant(const Mat3<Scalar>& m) {
    return m(0, 0) * m(1, 1) * m(2, 2) - m(0, 0) * m(1, 2) * m(2, 1) + m(1, 0) * m(0, 2) * m(2, 1) -
           m(1, 0) * m(0, 1) * m(2, 2) + m(2, 0) * m(0, 1) * m(1, 2) - m(2, 0) * m(0, 2) * m(1, 1);
}

/**
 * @brief Return the inverse of a 3x3 matrix.
 * @param m Mat3<scalar> used for this operation.
 * @return Inverse of the input matrix.
 * @throws SolverException 3x3 matrix not invertible.
 */
template <typename Scalar>
Mat3<Scalar> Inverse(const Mat3<Scalar>& m) {
    const Scalar det = Determinant(m);
    if (fabs(det) < 1.0e-10 || std::isnan(det)) {
        throw SolverException("3x3 matrix not invertible");
    }

    Mat3<Scalar> inv;
    inv(0, 0) = (m(1, 1) * m(2, 2) - m(1, 2) * m(2, 1)) / det;
    inv(0, 1) = (m(0, 2) * m(2, 1) - m(0, 1) * m(2, 2)) / det;
    inv(0, 2) = (m(0, 1) * m(1, 2) - m(0, 2) * m(1, 1)) / det;
    inv(1, 0) = (m(1, 2) * m(2, 0) - m(1, 0) * m(2, 2)) / det;
    inv(1, 1) = (m(0, 0) * m(2, 2) - m(0, 2) * m(2, 0)) / det;
    inv(1, 2) = (m(0, 2) * m(1, 0) - m(0, 0) * m(1, 2)) / det;
    inv(2, 0) = (m(1, 0) * m(2, 1) - m(1, 1) * m(2, 0)) / det;
    inv(2, 1) = (m(0, 1) * m(2, 0) - m(0, 0) * m(2, 1)) / det;
    inv(2, 2) = (m(0, 0) * m(1, 1) - m(0, 1) * m(1, 0)) / det;

    return inv;
}

/**
 * @brief Compute eigenvector/eigenvalue decomposition of a 3x3 matrix.
 * @param m Mat3<scalar> used for this operation.
 * @param eval1 Eval1.
 * @param eval2 Eval2.
 * @param eval3 Eval3.
 * @param evec1 Evec1.
 * @param evec2 Evec2.
 * @param evec3 Evec3.
 * @return True if the requested operation succeeds.
 */
template <typename Scalar>
bool SymmetricEigendecomposition(
    const Mat3<Scalar>& m,
    Scalar&             eval1,
    Scalar&             eval2,
    Scalar&             eval3,
    Vector<Scalar, 3>&  evec1,
    Vector<Scalar, 3>&  evec2,
    Vector<Scalar, 3>&  evec3) {
    unsigned int i{}, j{};
    Scalar       theta, t, c, s;
    Mat3<Scalar> eigenvectors = Mat3<Scalar>::Identity();
    Mat3<Scalar> rotation;
    Mat3<Scalar> matrix = m;
    const Scalar eps    = 1e-10;

    int iterations = 100;
    while (iterations--) {
        /*
         * Find largest off-diagonal elem.
         */
        if (fabs(matrix(0, 1)) < fabs(matrix(0, 2))) {
            if (fabs(matrix(0, 2)) < fabs(matrix(1, 2))) {
                i = 1, j = 2;
            } else {
                i = 0, j = 2;
            }
        } else {
            if (fabs(matrix(0, 1)) < fabs(matrix(1, 2))) {
                i = 1, j = 2;
            } else {
                i = 0, j = 1;
            }
        }

        /*
         * Converged?
         */
        if (fabs(matrix(i, j)) < eps) {
            break;
        }

        /*
         * Compute Jacobi-Rotation.
         */
        theta = 0.5 * (matrix(j, j) - matrix(i, i)) / matrix(i, j);
        t     = 1.0 / (fabs(theta) + sqrt(1.0 + theta * theta));
        if (theta < 0.0) {
            t = -t;
        }

        c = 1.0 / sqrt(1.0 + t * t);
        s = t * c;

        rotation       = Mat3<Scalar>::Identity();
        rotation(i, i) = rotation(j, j) = c;
        rotation(i, j)                  = s;
        rotation(j, i)                  = -s;

        matrix       = Transpose(rotation) * matrix * rotation;
        eigenvectors = eigenvectors * rotation;
    }

    if (iterations > 0) {
        /*
         * Sort and return.
         */
        std::array<int, 3>    sorted{};
        std::array<Scalar, 3> d = {matrix(0, 0), matrix(1, 1), matrix(2, 2)};

        if (d[0] > d[1]) {
            if (d[1] > d[2]) {
                sorted[0] = 0, sorted[1] = 1, sorted[2] = 2;
            } else {
                if (d[0] > d[2]) {
                    sorted[0] = 0, sorted[1] = 2, sorted[2] = 1;
                } else {
                    sorted[0] = 2, sorted[1] = 0, sorted[2] = 1;
                }
            }
        } else {
            if (d[0] > d[2]) {
                sorted[0] = 1, sorted[1] = 0, sorted[2] = 2;
            } else {
                if (d[1] > d[2]) {
                    sorted[0] = 1, sorted[1] = 2, sorted[2] = 0;
                } else {
                    sorted[0] = 2, sorted[1] = 1, sorted[2] = 0;
                }
            }
        }

        eval1 = d[sorted[0]];
        eval2 = d[sorted[1]];
        eval3 = d[sorted[2]];

        evec1 = Vector<Scalar, 3>(
            eigenvectors(0, sorted[0]), eigenvectors(1, sorted[0]), eigenvectors(2, sorted[0]));
        evec2 = Vector<Scalar, 3>(
            eigenvectors(0, sorted[1]), eigenvectors(1, sorted[1]), eigenvectors(2, sorted[1]));
        evec3 = Normalize(Cross(evec1, evec2));

        return true;
    }

    return false;
}

/**
 * @brief Read the space-separated components of a vector from a stream.
 * @param is Istream used for this operation.
 * @param vec Vec.
 * @return The same stream for chained operations.
 */
template <typename Scalar, int N>
std::istream& operator>>(std::istream& is, Vector<Scalar, N>& vec) {
    for (int i = 0; i < N; ++i) {
        is >> vec[i];
    }

    return is;
}

/**
 * @brief Output a vector by printing its space-separated compontens.
 * @param os Destination stream.
 * @param vec Vec.
 * @return The same stream for chained operations.
 */
template <typename Scalar, int N>
std::ostream& operator<<(std::ostream& os, const Vector<Scalar, N>& vec) {
    for (int i = 0; i < N - 1; ++i) {
        os << vec[i] << " ";
    }
    os << vec[N - 1];
    return os;
}

/**
 * @brief Compute the dot product of two vectors.
 * @param v0 First vertex.
 * @param v1 Second vertex.
 * @return Sum of componentwise products.
 */
template <typename Scalar, int N>
Scalar Dot(const Vector<Scalar, N>& v0, const Vector<Scalar, N>& v1) {
    Scalar p = v0[0] * v1[0];
    for (int i = 1; i < N; ++i) {
        p += v0[i] * v1[i];
    }

    return p;
}

/**
 * @brief Compute the Euclidean distance between two points.
 * @param v0 First vertex.
 * @param v1 Second vertex.
 * @return Euclidean distance in model units.
 */
template <typename Scalar, int N>
Scalar Distance(const Vector<Scalar, N>& v0, const Vector<Scalar, N>& v1) {
    Scalar dist(0), d;
    for (int i = 0; i < N; ++i) {
        d = v0[i] - v1[i];
        d *= d;
        dist += d;
    }

    return (Scalar)sqrt(dist);
}

/**
 * @brief Compute perpendicular vector (rotate vector counter-clockwise by 90 degrees).
 * @param v Vector in the active coordinate frame.
 * @return Computed value.
 */
template <typename Scalar>
Vector<Scalar, 2> Perp(const Vector<Scalar, 2>& v) {
    return Vector<Scalar, 2>(-v[1], v[0]);
}

/**
 * @brief Compute the cross product of two vectors (only valid for 3D vectors).
 * @param v0 First vertex.
 * @param v1 Second vertex.
 * @return Vector perpendicular to both inputs.
 */
template <typename Scalar>
Vector<Scalar, 3> Cross(const Vector<Scalar, 3>& v0, const Vector<Scalar, 3>& v1) {
    return Vector<Scalar, 3>(
        v0[1] * v1[2] - v0[2] * v1[1],
        v0[2] * v1[0] - v0[0] * v1[2],
        v0[0] * v1[1] - v0[1] * v1[0]);
}

}

#endif
