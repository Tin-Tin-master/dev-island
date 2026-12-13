#pragma once
#include <QByteArray>
#include <QList>
#include <initializer_list>

// Environment presence is part of its state: an empty value is still set.
// Restore both presence and bytes, including when a test returns early.
class ScopedEnvironment {
public:
    explicit ScopedEnvironment(std::initializer_list<const char *> names) {
        for(const auto *name:names)m_values.append({QByteArray(name),qgetenv(name),qEnvironmentVariableIsSet(name)});
    }
    ~ScopedEnvironment() {
        for(auto it=m_values.crbegin();it!=m_values.crend();++it){
            if(it->wasSet)qputenv(it->name.constData(),it->value);
            else qunsetenv(it->name.constData());
        }
    }
    ScopedEnvironment(const ScopedEnvironment &)=delete;
    ScopedEnvironment &operator=(const ScopedEnvironment &)=delete;
private:
    struct Value {QByteArray name,value;bool wasSet;};
    QList<Value> m_values;
};
