// FX01 (follow-up): a second implementation TU with a different file name.
// Compiled with the same macros as tests/consumer/src.cpp and linked together
// with it; the link must fail with a concrete duplicate-symbol diagnostic.
#include <asio/impl/src.hpp>
#include <mmsg/impl/src.hpp>
