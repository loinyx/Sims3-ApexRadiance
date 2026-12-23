#pragma once
#include <string>
namespace MenuCheck {
void Model(); // a feature's page as it should be written
void Wrong(const std::string& page); // "wrong": one mistake per rule of rules.py; "wrong-...": what else a rule looks for
} // namespace MenuCheck
