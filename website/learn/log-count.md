Count the info, warning, and error lines in a log file.

## Sample input

Save this as `app.log`.

~~~text
INFO Started
WARN Disk space low
INFO Saved
ERROR Write failed
~~~

## The Atom script

Save this as `log-count.atom`. The first loop reads the level at the start of each line and adds one to its count. The second prints each level in the same order every time.

~~~atom
use os
use text

counts = {}

for line in text.split(read(os.args[0]), '\n'):
    if line:
        level = text.split(line, ' ')[0]
        counts[level] = get(counts, level, 0) + 1

for level in ['INFO', 'WARN', 'ERROR']:
    print('{level} {get(counts, level, 0)}')
~~~

## Run it

Run this in the folder with both files.

~~~sh
atom run log-count.atom -- app.log
~~~

~~~text
INFO 2
WARN 1
ERROR 1
~~~

## Build an executable

With a C toolchain installed, build and run the same program.

~~~sh
atom build log-count.atom -o log-count
./log-count app.log
~~~

The executable prints the same counts. On Windows, use `log-count.exe` for the output name and run `./log-count.exe app.log`.
