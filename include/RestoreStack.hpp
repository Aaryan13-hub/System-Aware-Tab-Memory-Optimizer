#ifndef RESTORE_STACK_HPP
#define RESTORE_STACK_HPP

#include <vector>
#include "Optional.hpp"
#include <cstddef>

// Generic LIFO restore store
template <typename T>
class RestoreStack {
public:
    void push(const T& item) {
        _stack.push_back(item);
    }

    Optional<T> pop() {
        if (_stack.empty()) return Optional<T>();
        T top = _stack.back();
        _stack.pop_back();
        return top;
    }

    Optional<T> peek() const {
        if (_stack.empty()) return Optional<T>();
        return _stack.back();
    }

    std::size_t size() const {
        return _stack.size();
    }

private:
    std::vector<T> _stack;
};

#endif // RESTORE_STACK_HPP
