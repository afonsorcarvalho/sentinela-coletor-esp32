#include <unity.h>

void setUp(void) {}
void tearDown(void) {}

static int soma(int a, int b) { return a + b; }

void test_ambiente_de_teste_roda(void) {
    TEST_ASSERT_EQUAL_INT(4, soma(2, 2));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_ambiente_de_teste_roda);
    return UNITY_END();
}
