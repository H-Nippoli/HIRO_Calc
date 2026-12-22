#include "numeric_value.hpp"
#include <iomanip>
#include <sstream>
#include <stdexcept>
NumericValue::NumericValue() : kind_(NumberKind::ExactRational), rational_(0), approximate_(0.0) {}
NumericValue::NumericValue(const Rational &v)
    : kind_(NumberKind::ExactRational), rational_(v), approximate_(v.toDouble()) {}
NumericValue NumericValue::approximate(double v) {
    NumericValue n;
    n.kind_ = NumberKind::ApproximateReal;
    n.approximate_ = v;
    return n;
}
NumericValue NumericValue::decimal(std::string v) {
    NumericValue n;
    n.kind_ = NumberKind::DecimalLiteral;
    n.decimal_ = std::move(v);
    return n;
}
NumberKind NumericValue::kind() const {
    return kind_;
}
bool NumericValue::isExact() const {
    return kind_ == NumberKind::ExactRational;
}
const Rational &NumericValue::rational() const {
    if (!isExact())
        throw std::logic_error("Number is approximate");
    return rational_;
}
double NumericValue::toDouble() const {
    return isExact()                             ? rational_.toDouble()
           : kind_ == NumberKind::DecimalLiteral ? std::stod(decimal_)
                                                 : approximate_;
}
std::string NumericValue::toString() const {
    if (isExact())
        return rational_.toString();
    if (kind_ == NumberKind::DecimalLiteral)
        return decimal_;
    std::ostringstream s;
    s << std::setprecision(15) << approximate_;
    return s.str();
}
