#pragma once

#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "common/errors.hpp"

namespace rsn {

// Minimal deterministic long-option parser: `--name value`, `--name=value` and
// boolean flags. Every rejection names the offending option and value so the
// calling 4D code can report it verbatim.
class ArgParser {
 public:
  ArgParser(std::vector<std::string> value_options, std::vector<std::string> flag_options)
      : value_options_(std::move(value_options)), flag_options_(std::move(flag_options)) {}

  bool parse(const std::vector<std::string>& arguments, Failure& failure) {
    for (size_t i = 0; i < arguments.size(); ++i) {
      const std::string& token = arguments[i];
      if (token.size() > 2 && token.compare(0, 2, "--") == 0) {
        std::string name = token.substr(2);
        std::string inline_value;
        bool has_inline = false;
        const size_t equals = name.find('=');
        if (equals != std::string::npos) {
          inline_value = name.substr(equals + 1);
          name = name.substr(0, equals);
          has_inline = true;
        }
        if (is_flag(name)) {
          if (has_inline) {
            failure = fail(errors::kInvalidArgument,
                           "option --" + name + " does not take a value", {{"option", name}});
            return false;
          }
          values_[name].push_back("true");
          continue;
        }
        if (!is_value_option(name)) {
          failure = fail(errors::kInvalidArgument, "unknown option: --" + name,
                         {{"option", name}});
          return false;
        }
        std::string value;
        if (has_inline) {
          value = inline_value;
        } else {
          if (i + 1 >= arguments.size()) {
            failure = fail(errors::kInvalidArgument, "option --" + name + " requires a value",
                           {{"option", name}});
            return false;
          }
          value = arguments[++i];
        }
        values_[name].push_back(value);
        continue;
      }
      if (token == "-h") {
        values_["help"].push_back("true");
        continue;
      }
      if (!token.empty() && token[0] == '-' && token.size() > 1) {
        failure = fail(errors::kInvalidArgument, "unknown option: " + token, {{"option", token}});
        return false;
      }
      positionals_.push_back(token);
    }
    for (const auto& entry : values_) {
      if (entry.second.size() > 1 && entry.first != "input") {
        failure = fail(errors::kInvalidArgument,
                       "option --" + entry.first + " was specified more than once",
                       {{"option", entry.first}});
        return false;
      }
    }
    return true;
  }

  bool has(const std::string& name) const { return values_.find(name) != values_.end(); }

  std::string get(const std::string& name, const std::string& fallback = std::string()) const {
    const auto it = values_.find(name);
    if (it == values_.end() || it->second.empty()) {
      return fallback;
    }
    return it->second.front();
  }

  bool get_int(const std::string& name, int fallback, int minimum, int maximum, int& out,
               Failure& failure) const {
    if (!has(name)) {
      out = fallback;
      return true;
    }
    const std::string text = get(name);
    char* end = nullptr;
    const long value = std::strtol(text.c_str(), &end, 10);
    if (end == nullptr || *end != '\0' || text.empty()) {
      failure = fail(errors::kInvalidArgument,
                     "option --" + name + " expects an integer, got \"" + text + "\"",
                     {{"option", name}, {"value", text}});
      return false;
    }
    if (value < minimum || value > maximum) {
      failure = fail(errors::kInvalidArgument,
                     "option --" + name + " must be between " + std::to_string(minimum) +
                         " and " + std::to_string(maximum) + ", got " + text,
                     {{"option", name}, {"value", text}});
      return false;
    }
    out = static_cast<int>(value);
    return true;
  }

  bool get_double(const std::string& name, double fallback, double minimum, double maximum,
                  double& out, Failure& failure) const {
    if (!has(name)) {
      out = fallback;
      return true;
    }
    const std::string text = get(name);
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    if (end == nullptr || *end != '\0' || text.empty()) {
      failure = fail(errors::kInvalidArgument,
                     "option --" + name + " expects a number, got \"" + text + "\"",
                     {{"option", name}, {"value", text}});
      return false;
    }
    if (value < minimum || value > maximum) {
      failure = fail(errors::kInvalidArgument,
                     "option --" + name + " must be between " + std::to_string(minimum) +
                         " and " + std::to_string(maximum) + ", got " + text,
                     {{"option", name}, {"value", text}});
      return false;
    }
    out = value;
    return true;
  }

  const std::vector<std::string>& positionals() const { return positionals_; }

 private:
  bool is_flag(const std::string& name) const {
    for (const auto& option : flag_options_) {
      if (option == name) {
        return true;
      }
    }
    return name == "help" || name == "verbose" || name == "overwrite";
  }

  bool is_value_option(const std::string& name) const {
    for (const auto& option : value_options_) {
      if (option == name) {
        return true;
      }
    }
    return false;
  }

  std::vector<std::string> value_options_;
  std::vector<std::string> flag_options_;
  std::map<std::string, std::vector<std::string>> values_;
  std::vector<std::string> positionals_;
};

}  // namespace rsn
