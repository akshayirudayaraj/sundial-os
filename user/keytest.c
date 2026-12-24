#include "u_common.h"

int main() {
  for (;;) {
    printf("Enter a character: ");
    char c = getc();
    printf("%c\n", c);
  }

  exit(0);
}