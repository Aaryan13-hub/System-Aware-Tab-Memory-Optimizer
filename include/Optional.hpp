#ifndef OPTIONAL_HPP
#define OPTIONAL_HPP

template<typename T>
struct Optional {
    T val;
    bool _has_value;

    Optional() : _has_value(false) {}
    Optional(const T& v) : val(v), _has_value(true) {}
    
    bool has_value() const { return _has_value; }
    T& value() { return val; }
    const T& value() const { return val; }
    
    T* operator->() { return &val; }
    const T* operator->() const { return &val; }
    
    T& operator*() { return val; }
    const T& operator*() const { return val; }
    
    operator bool() const { return _has_value; }
};

#endif
