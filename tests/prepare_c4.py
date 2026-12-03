#!/usr/bin/env python3
import sys
from pathlib import Path


HEADER = '''#include "oisc.h"
#include "string.h"

int open(const char *path, int mode)
{
  (void)path;
  (void)mode;
  return 0;
}

int read(int fd, char *buf, int count)
{
  int i, c;
  (void)fd;
  i = 0;
  while (i < count && (c = getchar()) != 0)
    buf[i++] = c;
  return i;
}

int close(int fd)
{
  (void)fd;
  return 0;
}

'''


def main():
    if len(sys.argv) != 3:
        print("usage: prepare_c4.py INPUT OUTPUT", file=sys.stderr)
        return 2
    text = Path(sys.argv[1]).read_text()
    start = text.index("#include <stdio.h>")
    marker = "\nchar *p,"
    end = text.index(marker, start)
    Path(sys.argv[2]).write_text(HEADER + text[end + 1 :])
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
