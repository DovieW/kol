#pragma once
#include <QString>
#include <memory>
namespace kol {
class Focus {
  public:
    Focus();
    ~Focus();
    void listen();
    void mark();
    quint64 serial() const;
    bool unchanged() const;
    bool sameEditor() const;
    bool valid() const;
    bool password() const;
    bool terminal() const;
    void prepare();
    bool confirmed(const QString& value) const;
    bool direct(const QString& value);

  private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};
} // namespace kol
