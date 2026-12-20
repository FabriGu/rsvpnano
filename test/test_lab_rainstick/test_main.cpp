#include <unity.h>

// Placeholder owned by the Lab "rainstick" pick. The foundation ships it so the
// native_test filter matches; the pick branch replaces this file with its own
// host self-check (see its spec and src/lab/README.md).

void setUp() {}
void tearDown() {}

void test_rainstick_placeholder() { TEST_ASSERT_TRUE(true); }

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_rainstick_placeholder);
  return UNITY_END();
}
