#include "fixed_point.hpp"

#include <cmath>
#include <limits>

namespace dillen::kernel {

namespace {

constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();

FixedPointValue Fail(FixedPointStatus status) noexcept
{
    return {0, status};
}

std::uint64_t Magnitude(std::int64_t value) noexcept
{
    return value < 0 ? std::uint64_t{0} - static_cast<std::uint64_t>(value)
        : static_cast<std::uint64_t>(value);
}

FixedPointValue MultiplyDivideRounded(
    std::int64_t left, std::int64_t right, std::int64_t denominator) noexcept
{
    if (denominator == 0) return Fail(FixedPointStatus::DivideByZero);
    const auto first = Magnitude(left);
    const auto second = Magnitude(right);
    const auto divisor = Magnitude(denominator);
    constexpr std::uint64_t mask = 0xffffffffULL;
    const auto lowProduct = (first & mask) * (second & mask);
    const auto firstMiddle = (first >> 32) * (second & mask) + (lowProduct >> 32);
    const auto secondMiddle = (firstMiddle & mask) + (first & mask) * (second >> 32);
    const auto high = (first >> 32) * (second >> 32)
        + (firstMiddle >> 32) + (secondMiddle >> 32);
    const auto low = (secondMiddle << 32) | (lowProduct & mask);
    if (high >= divisor) return Fail(FixedPointStatus::Overflow);
    std::uint64_t quotient = 0;
    std::uint64_t remainder = high;
    if (high == 0)
    {
        quotient = low / divisor;
        remainder = low % divisor;
    }
    else
    {
        for (unsigned bit = 64; bit != 0; --bit)
        {
            remainder = (remainder << 1) | ((low >> (bit - 1)) & 1);
            if (remainder >= divisor)
            {
                remainder -= divisor;
                quotient |= std::uint64_t{1} << (bit - 1);
            }
        }
    }
    const bool negative = ((left < 0) != (right < 0)) != (denominator < 0);
    const std::uint64_t limit = negative ? std::uint64_t{1} << 63
        : static_cast<std::uint64_t>(kMax);
    if (quotient > limit) return Fail(FixedPointStatus::Overflow);
    if (remainder >= divisor - remainder)
    {
        if (quotient == limit) return Fail(FixedPointStatus::Overflow);
        ++quotient;
    }
    if (negative && quotient == (std::uint64_t{1} << 63))
        return {kMin, FixedPointStatus::Ok};
    const auto signedQuotient = static_cast<std::int64_t>(quotient);
    return {negative ? -signedQuotient : signedQuotient, FixedPointStatus::Ok};
}

// Round half away from zero on an exact numerator/denominator pair, without
// ever forming a quantity that could overflow: the quotient and remainder are
// computed first and only the remainder is doubled.
FixedPointValue DivideRounded(
    std::int64_t numerator,
    std::int64_t denominator
) noexcept
{
    if (denominator == 0)
    {
        return Fail(FixedPointStatus::DivideByZero);
    }
    // The single case where negation overflows.
    if (numerator == kMin && denominator == -1)
    {
        return Fail(FixedPointStatus::Overflow);
    }
    std::int64_t quotient = numerator / denominator;
    const std::int64_t remainder = numerator % denominator;
    if (remainder != 0)
    {
        // |remainder| * 2 >= |denominator| decides the round.
        //
        // Both magnitudes are taken as unsigned. `-denominator` is undefined
        // when denominator is kMin, and kMin is a value FixedDivide can be
        // handed directly; unsigned negation is defined for every input, so
        // the comparison becomes total instead of nearly-total.
        //
        // The doubling is rearranged rather than guarded: absRemainder is
        // strictly less than absDenominator, so absDenominator - absRemainder
        // cannot underflow, and comparing against it says the same thing as
        // comparing 2 * absRemainder against absDenominator without ever
        // forming a value that could overflow.
        const auto magnitude = [](std::int64_t value) noexcept
        {
            return value < 0
                ? 0ULL - static_cast<std::uint64_t>(value)
                : static_cast<std::uint64_t>(value);
        };
        const std::uint64_t absRemainder = magnitude(remainder);
        const std::uint64_t absDenominator = magnitude(denominator);
        const bool roundAway =
            absRemainder >= absDenominator - absRemainder;
        if (roundAway)
        {
            const bool negative = (numerator < 0) != (denominator < 0);
            const std::int64_t step = negative ? -1 : 1;
            if ((step > 0 && quotient > kMax - step)
                || (step < 0 && quotient < kMin - step))
            {
                return Fail(FixedPointStatus::Overflow);
            }
            quotient += step;
        }
    }
    return {quotient, FixedPointStatus::Ok};
}

}

FixedPointValue DecimalToInternal(double value) noexcept
{
    if (!std::isfinite(value))
    {
        return Fail(FixedPointStatus::NotFinite);
    }
    const double scaled =
        value * static_cast<double>(kDecimalInternalScale);
    // Bound before converting: casting an out-of-range double to int64 is
    // undefined behaviour, not a wrap.
    constexpr double kLimit = 9.0e18;
    if (!(scaled > -kLimit && scaled < kLimit))
    {
        return Fail(FixedPointStatus::Overflow);
    }
    // Half away from zero, matching every other rounding decision here.
    const double rounded = scaled < 0.0
        ? -std::floor(-scaled + 0.5)
        : std::floor(scaled + 0.5);
    return {static_cast<std::int64_t>(rounded), FixedPointStatus::Ok};
}

FixedPointValue InternalToStorage(
    std::int64_t internalScaled,
    double& output
) noexcept
{
    output = 0.0;
    constexpr std::int64_t kRatio =
        kDecimalInternalScale / kDecimalStorageScale;
    static_assert(
        kDecimalInternalScale % kDecimalStorageScale == 0,
        "the internal scale must be a whole multiple of the storage scale"
    );
    const FixedPointValue quantised = DivideRounded(internalScaled, kRatio);
    if (!quantised)
    {
        return quantised;
    }
    // Exact: |scaled| well under 2^53 for any value the engine can hold, and
    // the divisor is a power of ten that the double can represent.
    output = static_cast<double>(quantised.scaled)
        / static_cast<double>(kDecimalStorageScale);
    return {quantised.scaled, FixedPointStatus::Ok};
}

FixedPointValue IntegerToInternal(std::int64_t value) noexcept
{
    if (value > kMax / kDecimalInternalScale
        || value < kMin / kDecimalInternalScale)
    {
        return Fail(FixedPointStatus::Overflow);
    }
    return {value * kDecimalInternalScale, FixedPointStatus::Ok};
}

FixedPointValue InternalToInteger(
    std::int64_t internalScaled,
    std::int64_t& output
) noexcept
{
    output = 0;
    const FixedPointValue whole =
        DivideRounded(internalScaled, kDecimalInternalScale);
    if (whole)
    {
        output = whole.scaled;
    }
    return whole;
}

FixedPointValue FixedAdd(std::int64_t left, std::int64_t right) noexcept
{
    if ((right > 0 && left > kMax - right)
        || (right < 0 && left < kMin - right))
    {
        return Fail(FixedPointStatus::Overflow);
    }
    return {left + right, FixedPointStatus::Ok};
}

FixedPointValue FixedSubtract(std::int64_t left, std::int64_t right) noexcept
{
    if (right == kMin)
    {
        // -kMin is not representable; fold into the add path only when safe.
        return left < 0
            ? FixedPointValue{left - right, FixedPointStatus::Ok}
            : Fail(FixedPointStatus::Overflow);
    }
    // Subtraction is checked directly instead of being routed through
    // FixedAdd(left, -right).
    //
    // That routing negated `right` before anything had tested it, and
    // negating kMin has no representable result -- undefined behaviour on the
    // way to the overflow check meant to prevent it. Refusing every kMin
    // right-hand side would fix the UB but reject representable answers:
    // kMin - kMin is 0 and -1 - kMax is exactly kMin.
    //
    // Both bounds below are formed by adding a value of the opposite sign to a
    // limit, so neither can overflow while being computed.
    if ((right < 0 && left > kMax + right)
        || (right > 0 && left < kMin + right))
    {
        return Fail(FixedPointStatus::Overflow);
    }
    return {left - right, FixedPointStatus::Ok};
}

FixedPointValue FixedMultiply(std::int64_t left, std::int64_t right) noexcept
{
    if (left == 0 || right == 0) return {0, FixedPointStatus::Ok};
    if (Magnitude(left) <= static_cast<std::uint64_t>(kMax) / Magnitude(right))
        return DivideRounded(left * right, kDecimalInternalScale);
    return MultiplyDivideRounded(left, right, kDecimalInternalScale);
}

FixedPointValue FixedSquareRoot(std::int64_t value) noexcept
{
    if (value < 0) return Fail(FixedPointStatus::NotFinite);
    if (value > kMax / kDecimalInternalScale) return Fail(FixedPointStatus::Overflow);
    const auto radicand = value * kDecimalInternalScale;
    std::int64_t lower = 0;
    std::int64_t upper = 3037000500;
    while (lower + 1 < upper)
    {
        const auto middle = lower + (upper - lower) / 2;
        if (middle <= radicand / middle) lower = middle;
        else upper = middle;
    }
    if (radicand - lower * lower > lower) ++lower;
    return {lower, FixedPointStatus::Ok};
}

FixedPointValue FixedDivide(std::int64_t left, std::int64_t right) noexcept
{
    if (right == 0)
    {
        return Fail(FixedPointStatus::DivideByZero);
    }
    if (Magnitude(left) <= static_cast<std::uint64_t>(kMax / kDecimalInternalScale))
        return DivideRounded(left * kDecimalInternalScale, right);
    return MultiplyDivideRounded(left, kDecimalInternalScale, right);
}

}
