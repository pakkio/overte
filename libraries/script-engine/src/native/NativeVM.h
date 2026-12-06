//
//  NativeVM.h
//  libraries/script-engine/src/native
//
//  Common interface of the native Lua and Python virtual machines.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef overte_NativeVM_h
#define overte_NativeVM_h

#include <functional>
#include <memory>
#include <string>

// Deliberately free of Qt and language headers: Python.h and Qt both define "slots".
class NativeVM {
public:
    // Calls a bridge function. "arguments" is a JSON array, the result is {"r": value} or {"e": message}.
    using Invoke = std::function<std::string(const std::string& name, const std::string& arguments)>;

    virtual ~NativeVM() = default;

    // All of these return an empty string on success, or the error to print.
    // "library" is the source of overte.lua / overte.py.
    virtual std::string load(const std::string& library, const std::string& source, const std::string& name) = 0;
    // "arguments" is the JSON array [event, argument, extra].
    virtual std::string dispatch(const std::string& arguments) = 0;
};

std::unique_ptr<NativeVM> createNativeLua(NativeVM::Invoke invoke);

// Returns nullptr when Interface was built without Python.
std::unique_ptr<NativeVM> createNativePython(NativeVM::Invoke invoke);
bool isNativePythonAvailable();

#endif // overte_NativeVM_h
