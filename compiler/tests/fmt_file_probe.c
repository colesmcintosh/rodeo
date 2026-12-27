#include "../fmt_file.h"

int main(int argc, char **argv) {
    return argc == 2 ? rdc_fmt_file(argv[1], stderr) : 2;
}
