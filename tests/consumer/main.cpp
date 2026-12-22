// X01/X02 consumer entry: calls the two exercise functions from separate
// translation units. Only the public umbrella header is used.
#include <mmsg/mmsg.hpp>

#include <cstdio>

bool exercise_primitives();
bool exercise_algorithms();

int main() {
  if (!exercise_primitives()) {
    std::fprintf(stderr, "exercise_primitives failed\n");
    return 1;
  }
  if (!exercise_algorithms()) {
    std::fprintf(stderr, "exercise_algorithms failed\n");
    return 2;
  }
  std::printf("consumer ok\n");
  return 0;
}
