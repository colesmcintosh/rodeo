#include "../fmt_file.h"

#include <assert.h>
#include <string.h>

int main(void) {
    FILE *errors = tmpfile();
    assert(errors);
    assert(rdc_fmt_file(NULL, errors) == 1);
    assert(rdc_fmt_file("", NULL) == 1);
    assert(ftell(errors) == 0);

    /* The OS supplies the detail for an empty path. Check Rodeo's framing. */
    assert(rdc_fmt_file("", errors) == 1);
    rewind(errors);
    char line[512];
    assert(fgets(line, sizeof line, errors));
    assert(strstr(line, "error: cannot read ``: ") == line);
    assert(fgets(line, sizeof line, errors));
    assert(!strcmp(line, "fix: pass a readable .rodeo file\n"));
    assert(fgetc(errors) == EOF && feof(errors));
    assert(!fclose(errors));
}
