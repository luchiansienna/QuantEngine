#pragma once

#include <cmath>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

inline std::vector<std::string> csvFields(const std::string& row) {
    std::istringstream stream(row);
    std::vector<std::string> fields;
    std::string field;
    while (std::getline(stream, field, ',')) {
        const auto first = field.find_first_not_of(" \t\r");
        const auto last = field.find_last_not_of(" \t\r");
        fields.push_back(first == std::string::npos ? "" : field.substr(first, last - first + 1));
    }
    return fields;
}

inline double parseNumber(const std::string& field, double minimum) {
    std::size_t end = 0;
    const double value = std::stod(field, &end);
    if (end != field.size() || !std::isfinite(value) || value < minimum) {
        throw std::runtime_error("invalid numeric value");
    }
    return value;
}
