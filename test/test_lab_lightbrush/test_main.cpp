#include <unity.h>

// Placeholder owned by the Lab "lightbrush" pick. The foundation ships it so the
// native_test filter matches; the pick branch replaces this file with its own
// host self-check (see its spec and src/lab/README.md).

void setUp() {}
void tearDown() {}

void test_lightbrush_placeholder() { TEST_ASSERT_TRUE(true); }

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_lightbrush_placeholder);
  return UNITY_END();
}
