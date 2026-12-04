"""Small independent exercises for the website, in addition to the specification."""

from dataclasses import dataclass
from textwrap import dedent


@dataclass(frozen=True)
class Example:
    title: str
    introduction: str
    source: str
    output: str
    takeaway: str

    def markdown(self):
        return (
            f"## {self.title}\n\n{self.introduction}\n\n"
            f"~~~atom\n{self.source}\n~~~\n\n"
            f"~~~text\n{self.output}\n~~~\n\n{self.takeaway}\n"
        )


@dataclass(frozen=True)
class Topic:
    path: str
    group: str
    title: str
    introduction: str
    examples: tuple[Example, ...]
    related: tuple[str, ...] = ()


def example(title, introduction, source, output, takeaway):
    return Example(title, introduction, dedent(source).strip(), output, takeaway)


def topic(path, group, title, introduction, *examples, related=()):
    return Topic(path, group, title, introduction, examples, related)


TOPICS = (
    topic("null", "Data types", "Null",
          "Use null to represent an absent value. A dictionary lookup can return it when the key is missing. Check it before using the result if missing data is possible.",
          example("Check a missing field", "This record has a name field and no nickname.", """
              player = {name = 'Ada'}
              print(player.nickname == null)
          """, "true", "The comparison tells you the nickname lookup produced no value."),
          related=("null-handling", "dictionaries")),
    topic("booleans", "Data types", "Booleans",
          "A boolean records a yes-or-no answer. Conditions and comparisons use the values true and false.",
          example("Store the result of a comparison", "Check whether a score is high enough to pass.", """
              score = 8
              passed = score >= 5
              print(passed)
          """, "true", "The comparison produces true because 8 is at least 5."),
          related=("logical-operators", "if")),
    topic("integers", "Data types", "Integers",
          "An integer is a whole number, such as a count, an index, or a score. An ordinary integer literal uses a signed 64-bit representation.",
          example("Write a number in two bases", "Hexadecimal is useful when values represent bytes or bit patterns.", """
              print(42)
              print(0x2a)
              print(type(42) == i64)
          """, "42\n42\ntrue", "Both literals describe the same number. The 0x prefix tells Atom to read hexadecimal digits.")),
    topic("floating-point", "Data types", "Floating-point numbers",
          "Use a floating-point number for quantities that can have fractional parts. Atom uses binary64 for ordinary floating-point literals. Some decimal values are approximate in binary.",
          example("Divide a measurement", "Divide a length of 5 into two equal pieces.", """
              half = 5 / 2
              print(half)
              print(type(half) == f64)
          """, "2.5\ntrue", "Division produces a floating-point value even when both inputs are integers.")),
    topic("arrays", "Collections", "Arrays",
          "An array keeps values in order. Use one for a list of scores, notes, or work items when position matters.",
          example("Read the first score", "Create an array with square brackets and use index zero for its first element.", """
              scores = [8, 12]
              print(scores[0])
          """, "8", "The first item is 8. The next item is at index 1."),
          example("Append a score", "Use add() when a new item belongs at the end.", """
              scores = [8, 12]
              add(scores, 15)
              print(scores[2])
          """, "15", "The array grew by one item. See add() for inserting between existing items."),
          related=("indexing", "slicing", "add")),
    topic("dictionaries", "Collections", "Dictionaries",
          "A dictionary stores values under keys. Use it when a name such as health is more useful than a position such as item 2.",
          example("Create a dictionary", "Use braces and give each field a name and a starting value.", """
              player = {
                  name = 'Ada'
                  health = 100
              }
              print(count(player))
          """, "2", "The dictionary has two entries."),
          example("Read a field", "Dot syntax is convenient when you know the field name while writing the program.", """
              player = {name = 'Ada', health = 100}
              print(player.name)
          """, "Ada", "The name field contains the text Ada."),
          example("Change an existing field", "Subtract ten from the recorded health.", """
              player = {health = 100}
              player.health -= 10
              print(player.health)
          """, "90", "The update changes the existing entry."),
          example("Add a new key", "Use brackets when the key comes from a variable.", """
              player = {name = 'Ada'}
              field = 'score'
              player[field] = 5
              print(player.score)
          """, "5", "Assigning to the missing key creates it."),
          example("Remove a key", "Pass the dictionary and the key to remove().", """
              player = {name = 'Ada', bonus = 5}
              print(remove(player, 'bonus'))
              print(count(player))
          """, "5\n1", "remove() returns the deleted value. The name field remains."),
          example("Visit keys and values", "Give the loop two bindings to read a key and its value together.", """
              player = {name = 'Ada', health = 90}
              for key, value in player:
                  print('{key}: {value}')
          """, "name: Ada\nhealth: 90", "The dictionary visits the keys in insertion order."),
          example("Copy a dictionary", "Make a separate top-level dictionary before changing the copy.", """
              player = {health = 90}
              saved = copy(player)
              saved.health = 100
              print(player.health)
          """, "90", "The original field is unchanged. A shallow copy still shares any nested objects."),
          related=("get", "set", "copy", "iteration")),
    topic("hybrid-collections", "Collections", "Hybrid collections",
          "A hybrid table stores an ordered sequence and named fields together. It is useful when a list has a little metadata alongside its items.",
          example("Name a sequence", "Put positional values first and give the collection a label.", """
              queue = {8, 12, label = 'scores'}
              print(queue[0])
              print(queue.label)
          """, "8\nscores", "An integer selects a sequence item. The label is a separate keyed entry."),
          related=("arrays", "dictionaries", "iteration")),
    topic("indexing", "Collections", "Indexing",
          "Indexing reads a particular value from a collection or text. Choose a position for a sequence and a key for a dictionary.",
          example("Look up a key at runtime", "The variable key holds the name to look up.", """
              player = {health = 90}
              key = 'health'
              print(player[key])
          """, "90", "Brackets let the program decide which field to read. See get() to provide a fallback."),
          related=("get", "slicing")),
    topic("slicing", "Collections", "Slicing",
          "A slice selects part of a value. A range includes its start and stops before its end, so adjacent slices can meet at the same boundary.",
          example("Take the first two scores", "Use the range 0..2 inside brackets.", """
              scores = [8, 12, 15]
              first = scores[0..2]
              print(first[0])
              print(first[1])
          """, "8\n12", "Index 2 is the stopping point. The element at that index is outside the slice."),
          related=("indexing", "ranges", "type-descriptors-and-packed-data")),
    topic("iteration", "Collections", "Iteration",
          "Iteration visits values one at a time. Use a for loop when you want to do the same work for every item.",
          example("Visit a list in order", "Give each visited value the name score inside the loop.", """
              for score in [8, 12]:
                  print(score)
          """, "8\n12", "The loop runs twice. Each iteration gives score the next value."),
          related=("for", "dictionaries", "ranges")),
    topic("destructuring", "Collections", "Destructuring",
          "Destructuring pulls several pieces out of one value into separate bindings. It is useful when a small group of values belongs together.",
          example("Name the parts of a pair", "Unpack the two entries in order.", """
              [width, height] = [5, 3]
              print(width * height)
          """, "15", "width holds 5 and height holds 3. The program multiplies the two values."),
          related=("spreading", "rest-bindings-and-missing-entries")),
    topic("spreading", "Collections", "Spreading",
          "Spreading inserts items from an existing collection into a new collection or a call. Use it when you want to keep the original and assemble a different set of items.",
          example("Extend an array without mutating it", "Use three dots to insert the starting scores.", """
              starting = [8, 12]
              updated = [...starting, 15]
              print(count(starting))
              print(count(updated))
          """, "2\n3", "The new array has three items. The original still has two."),
          related=("destructuring", "copy")),
    topic("arithmetic-operators", "Operators", "Arithmetic operators",
          "Arithmetic operators calculate a new number. Use parentheses when you want a group to be evaluated first.",
          example("Calculate the cost of two items", "Add the unit costs before multiplying by quantity.", """
              print((8 + 2) * 3)
              print(7 % 3)
          """, "30\n1", "The first expression produces 30. The percent operator gives the remainder after division."),
          related=("operator-precedence", "floating-point")),
    topic("comparison-operators", "Operators", "Comparison operators",
          "A comparison produces a boolean. Use comparisons to check ordering or equality before deciding what to do next.",
          example("Check a score against a target", "Use >= for at least, and == for equality.", """
              score = 10
              print(score >= 8)
              print(score == 8)
          """, "true\nfalse", "Ten is at least eight, but the two numbers are different."),
          related=("booleans", "if")),
    topic("logical-operators", "Operators", "Logical operators",
          "Use and, or, and not to work with conditions. With and and or, Atom can skip the second expression when the first already determines the result.",
          example("Decide whether a player can enter", "Both checks must succeed for this condition to be true.", """
              has_key = true
              door_open = false
              print(has_key and door_open)
              print(has_key or door_open)
              print(not door_open)
          """, "false\ntrue\ntrue", "Only one value is true, so and is false and or is true. not reverses the truth of door_open."),
          related=("booleans", "short-circuiting-and-null-access")),
    topic("bitwise-operators", "Operators", "Bitwise operators",
          "Bitwise operators work on the bits of an integer. They are useful for flags or binary data where each bit carries a separate piece of information.",
          example("Turn on and test a flag", "Use a left shift to make a mask, a bitwise OR to set that bit, and a bitwise AND to inspect it.", """
              visible = 1 << 2
              flags = 0 | visible
              print((flags & visible) == visible)
          """, "true", "The mask identifies the third bit, counting from the low bit. That bit is now set."),
          related=("integers", "arithmetic-and-bitwise-operations")),
    topic("assignment-operators", "Operators", "Assignment operators",
          "Assignment stores a value in a binding or collection entry. A compound assignment uses the previous value to calculate its replacement.",
          example("Increment a counter", "Start at zero and update the same binding twice.", """
              count_done = 0
              count_done += 1
              count_done += 1
              print(count_done)
          """, "2", "Each += adds one to the value already stored in count_done."),
          related=("scope-and-assignment", "constants-and-reassignment")),
    topic("null-handling", "Operators", "Null handling",
          "Use optional member access when the receiver might be null. Use null coalescing to provide a backup value only when a result is null.",
          example("Choose a display name", "The player object is absent, so the expression supplies a fallback.", """
              player = null
              print(player?.name ?? 'Guest')
              print(false ?? true)
          """, "Guest\nfalse", "Optional access yields null here. The fallback is used for that result, while false is preserved."),
          related=("null", "dictionaries")),
    topic("ranges", "Operators", "Ranges",
          "A range describes consecutive integer positions. The start is included and the end is excluded.",
          example("Visit three integers", "Use a range as the input to a loop.", """
              for number in 0..3:
                  print(number)
          """, "0\n1\n2", "The loop stops before 3. This convention also applies when you use a range to slice."),
          related=("slicing", "for")),
    topic("if", "Control flow", "If",
          "Use if when a step should run only if a condition allows it.",
          example("Print a status for a living player", "Compare health with zero before printing.", """
              health = 50

              if health > 0:
                  print('Alive')
          """, "Alive", "The comparison is true, so Atom enters the indented block."),
          related=("else", "elif")),
    topic("else", "Control flow", "Else",
          "Use else for the fallback when the preceding conditions in an if chain are false.",
          example("Choose a fallback status", "This time health is zero.", """
              health = 0

              if health > 0:
                  print('Alive')
              else:
                  print('Dead')
          """, "Dead", "The if condition is false. The else block runs."),
          related=("if", "elif")),
    topic("elif", "Control flow", "Elif",
          "Use elif when there is another condition to check after an earlier condition fails. Atom runs the first matching block.",
          example("Detect critical health", "Test for zero health before testing the low-health threshold.", """
              health = 20

              if health <= 0:
                  print('Dead')
              elif health < 25:
                  print('Critical health')
              else:
                  print('Healthy')
          """, "Critical health", "The first condition fails and the second succeeds, so the else block is skipped."),
          related=("if", "else")),
    topic("while", "Control flow", "While loops",
          "A while loop repeats while its condition holds. Use it when you know what should stop the loop, but the number of repetitions depends on the work.",
          example("Count up to a limit", "Advance the counter inside the loop so the condition can eventually become false.", """
              number = 0

              while number < 3:
                  print(number)
                  number += 1
          """, "0\n1\n2", "After printing 2, the counter reaches 3 and the loop stops."),
          related=("for", "break", "continue")),
    topic("for", "Control flow", "For loops",
          "A for loop gets its values from something iterable, such as an array or a range. Use it when the data tells you how many steps to take.",
          example("Print every score", "Atom assigns each element in turn to score.", """
              scores = [8, 12, 15]
              for score in scores:
                  print(score)
          """, "8\n12\n15", "The loop ends after visiting the last item."),
          related=("iteration", "ranges", "while")),
    topic("break", "Control flow", "Break",
          "Use break to leave the nearest loop early. It is useful when continuing after a match would waste work.",
          example("Stop at the first passing score", "Print the first score of at least 8, then end the loop.", """
              for score in [3, 8, 12]:
                  if score >= 8:
                      print(score)
                      break
          """, "8", "The loop finds 8 and stops. It never checks the last score."),
          related=("continue", "for")),
    topic("continue", "Control flow", "Continue",
          "Use continue to skip the rest of the current loop iteration and move on to the next item.",
          example("Skip empty names", "Skip the print when the current name is empty.", """
              for name in ['Ada', '', 'Lin']:
                  if name == '':
                      continue
                  print(name)
          """, "Ada\nLin", "Only the empty item is skipped. The loop still visits Lin."),
          related=("break", "for")),
)

TOPICS += (
    topic("variables", "Language basics", "Variables",
          "A variable is a name your program can use to find a value. Assignment creates or updates the binding between the name and the value.",
          example("Save a score and update it", "Start with a score of four and add another point.", """
              score = 4
              score = score + 1
              print(score)
          """, "5", "The right side uses the old value. Atom then assigns the result to score."),
          related=("constants-and-reassignment", "scope-and-assignment")),
    topic("parameters", "Functions", "Parameters",
          "A parameter is a name for an input a function needs. The value you supply when you call the function is its argument.",
          example("Provide two inputs", "The first argument supplies width and the second supplies height.", """
              func area(width, height):
                  return width * height

              print(area(5, 3))
          """, "15", "The parameter names are local to area(). The caller receives the result."),
          related=("default-arguments", "return-values")),
    topic("default-arguments", "Functions", "Default arguments",
          "A default value lets callers omit a trailing argument. Use it when most callers want the same value but some need to choose a different one.",
          example("Use a default or give an override", "Set the normal step to one.", """
              func advance(position, step = 1):
                  return position + step

              print(advance(10))
              print(advance(10, 5))
          """, "11\n15", "The first call uses the default step of 1. The second call passes its own step."),
          related=("parameters", "variadic-arguments")),
    topic("variadic-arguments", "Functions", "Variadic arguments",
          "A variadic function accepts a variable number of arguments. A final parameter prefixed with three dots gathers the extra inputs into an array.",
          example("Count the extra names", "Keep the first name separate and accept as many additional names as the caller supplies.", """
              func invite(first, ...others):
                  print(first)
                  print(count(others))

              invite('Ada', 'Lin', 'Sam')
          """, "Ada\n2", "Ada fills the required parameter. Lin and Sam go into the others array."),
          related=("parameters", "arrays")),
    topic("return-values", "Functions", "Return values",
          "Returning a value sends the result to the caller. Use return to produce a value another expression can use or to leave a function early.",
          example("Use a returned result", "Store the value produced by double().", """
              func double(value):
                  return value * 2

              answer = double(6)
              print(answer)
          """, "12", "The caller receives 12 and can store it or pass it to another function."),
          related=("parameters", "recursion")),
    topic("anonymous-functions", "Functions", "Anonymous functions",
          "An anonymous function has no declaration name. It is still a value you can save in a variable or pass to another function.",
          example("Save a function in a variable", "Assign a function expression to twice, then call it.", """
              twice = func(value):
                  return value * 2

              print(twice(7))
          """, "14", "twice holds the function value. The parentheses call it with 7."),
          related=("closures-and-captured-bindings", "callbacks")),
    topic("recursion", "Functions", "Recursion",
          "Recursion is when a function calls itself to solve a smaller part of the same problem. Give it a stopping case so it does not keep calling itself indefinitely.",
          example("Add the integers from one to a limit", "Each call decreases the limit until it reaches zero.", """
              func total(limit):
                  if limit == 0:
                      return 0
                  return limit + total(limit - 1)

              print(total(4))
          """, "10", "The calls build 4 + 3 + 2 + 1 + 0. The zero case stops the recursion."),
          related=("function-signatures", "if")),
    topic("callbacks", "Functions", "Callbacks",
          "A callback is a function you pass to other code so that code can call it later. A collection operation can use a callback to decide how to transform each item.",
          example("Transform every item", "Pass double without parentheses, so collection.map receives the function itself.", """
              use collection

              func double(value):
                  return value * 2

              scores = collection.map([2, 3], double)
              print(scores[0], scores[1])
          """, "4 6", "collection.map calls double once for each input and collects its return values."),
          related=("anonymous-functions", "closures-and-captured-bindings", "ownership-and-call-boundaries")),
    topic("coroutines", "Concurrency", "Coroutines",
          "A coroutine is work that can pause and resume at the point where it left off. Use one when several activities need to take turns in the same VM.",
          example("Pause between two messages", "Each resume runs until a yield or the final return.", """
              use task

              func steps():
                  yield 'first'
                  return 'second'

              step = create(coroutine, steps)
              print(task.resume(step))
              print(task.resume(step))
          """, "first\nsecond", "The first resume pauses at yield. The next resume completes the function."),
          related=("workers", "create")),
    topic("workers", "Concurrency", "Workers",
          "A worker runs on a separate native thread with its own VM. Use workers for work that can run independently, then wait for the result when you need it.",
          example("Compute a result on a worker", "Start the worker with a function and one argument.", """
              use task

              func twice(value):
                  return value * 2

              worker = task.spawn(twice, 6)
              print(task.wait(worker))
          """, "12", "The worker returns 12, and task.wait hands that result back to the caller."),
          related=("coroutines", "channels")),
    topic("channels", "Concurrency", "Channels",
          "A channel is a bounded queue for passing copied messages between tasks. A sender puts a value in the queue, and a receiver takes the next one.",
          example("Send and receive one message", "A capacity of one is enough for this example.", """
              use task

              queue = task.channel(1)
              try:
                  task.send(queue, 'ready')
                  message = task.receive(queue)
                  print(message.value)
              finally:
                  task.close(queue)
          """, "ready", "The receive operation returns a record with the sent value. Finally closes the queue."),
          related=("workers", "exceptions")),
)

LESSONS = {
    "scope-and-assignment": (
        example("Compare a module binding and a local binding",
                "Scope tells you which part of a program a name belongs to. Functions can read a module-level name. A new assignment inside a function can create a local name.",
                """
                limit = 10

                func read_limit():
                    return limit

                func local_limit():
                    limit = 3
                    return limit

                print(read_limit())
                print(local_limit())
                print(limit)
                """, "10\n3\n10",
                "The local assignment in local_limit() does not change the module’s limit. This lets a function use temporary names safely."),
    ),
    "constants-and-reassignment": (
        example("Keep a setting bound to the same value",
                "Use const when a name should stay bound to the same value. This makes an accidental reassignment a mistake the compiler can catch.",
                """
                const retries = 3
                print(retries)
                """, "3", "Other code can read retries. Assigning a different value to retries would be a compile error."),
        example("Change a field held by a constant binding",
                "A constant binding to a dictionary keeps the dictionary itself assigned to that name.",
                """
                const settings = {sound = true}
                settings.sound = false
                print(settings.sound)
                """, "false", "The dictionary changed. The name settings still refers to the same dictionary."),
    ),
    "closures-and-captured-bindings": (
        example("Create a counter that remembers its value",
                "A closure is a function that remembers variables from the surrounding function after that function returns. Use it to keep state without putting it in a module-level variable.",
                """
                func counter():
                    value = 0

                    return func():
                        value += 1
                        return value

                next = counter()

                print(next())
                print(next())
                print(next())
                """, "1\n2\n3",
                "The returned function remembers value. Each call updates the same variable instead of starting over."),
        example("Give two counters independent state",
                "Each call to counter() runs the outer function again and creates a fresh value.",
                """
                func counter():
                    value = 0

                    return func():
                        value += 1
                        return value

                first = counter()
                second = counter()

                print(first())
                print(first())
                print(second())
                """, "1\n2\n1",
                "The first counter reaches 2. The second counter starts from its own zero, so its first call returns 1."),
    ),
    "methods-and-receivers": (
        example("Call a method on its dictionary",
                "A method is a function stored in a collection. The receiver is the collection the method works on. Dot access supplies that receiver when the function has self as its first required parameter.",
                """
                func describe(self):
                    return 'Hello, {self.name}!'

                player = {name = 'Ada', greet = describe}
                print(player.greet())
                """, "Hello, Ada!",
                "The call supplies player as self, so the function can read the name field from that dictionary."),
        example("Keep a method for later",
                "Saving the value reached through a dot keeps its receiver. This is useful when another part of the program will call it later.",
                """
                func describe(self):
                    return self.name

                player = {name = 'Ada', describe = describe}
                announce = player.describe
                print(announce())
                """, "Ada", "announce still uses player as its receiver. Accessing the function by key instead returns the stored function without binding a receiver."),
    ),
    "function-signatures": (
        example("Declare a named function",
                "Give an operation a name when you want to use it again. A function signature lists the inputs a call can supply.",
                """
                func square(value):
                    return value * value

                print(square(4))
                """, "16", "A call to square passes 4 into value and receives 16."),
    ),
    "type-descriptors-and-packed-data": (
        example("Choose a fixed-width buffer",
                "Packed arrays hold their elements next to each other in memory. Use one for a binary buffer or when native code expects a particular element size.",
                """
                bytes = create(u8, 3)
                bytes[0] = 42
                print(type(bytes[0]) == u8)
                print(bytes[0])
                """, "true\n42", "Each element has an unsigned eight-bit representation. The array still has three elements."),
        example("Give each record two fields",
                "A packed layout is a recipe for how the fields of a record are stored. Reuse it for an array of points.",
                """
                use binary
                point = binary.layout({x = f32, y = f32})
                points = create(point, 2)
                points[0].x = 4
                print(points[0].x)
                """, "4", "The first record's x field is updated in the array's storage."),
        example("Read and request a type",
                "A type descriptor names a runtime representation. Use type to inspect a value and convert to request another representation.",
                """
                wide = 42
                narrow = convert(u8, wide)
                print(type(wide) == i64)
                print(type(narrow) == u8)
                """, "true\ntrue", "The original integer is i64. The conversion creates a value represented as u8."),
    ),
    "exceptions": (
        example("Catch a problem and clean up",
                "An exception stops the normal path through a block. Catch it where you can handle the problem. Use finally for work that must happen when the block exits.",
                """
                try:
                    throw 'missing input'
                catch problem:
                    print(problem)
                finally:
                    print('cleanup')
                """, "missing input\ncleanup", "The catch prints the thrown value. The finally block runs after the handler."),
        example("Close a real resource",
                "A file has an operating-system resource behind it. Close the handle in finally so it is released if the write raises.",
                """
                use fs
                path = fs.temporary_file()
                handle = fs.open(path, 'w')
                try:
                    write(handle, 'Atom')
                finally:
                    fs.close(handle)

                print(read(path))
                fs.remove(path)
                """, "Atom", "Closing the handle releases it and flushes the write before the file is read by name."),
    ),
    "modules-and-projects": (
        example("Import the math module",
                "A module keeps related functions under a name. Import it when your program needs those functions.",
                """
                use math
                print(math.abs(-5))
                """, "5", "use makes math available in this file. The call selects its abs function."),
    ),
    "describe-the-c-abi": (
        example("Bind and call one C function on Linux",
                "The ABI is the set of rules about how a program calls native code. Match the C argument and result types when creating a binding. This example uses glibc and its C abs function.",
                """
                use ffi
                lib = ffi.load('libc.so.6')
                try:
                    absolute = ffi.bind(lib, 'abs', [i32], i32)
                    print(absolute(-7))
                finally:
                    ffi.close(lib)
                """, "7", "The binding describes one signed 32-bit input and a signed 32-bit result. Use the right library for your target system."),
    ),
    "operator-precedence": (
        example("Choose which operation should happen first", "Atom groups multiplication before addition. Parentheses change the grouping.", """
            print(2 + 3 * 4)
            print((2 + 3) * 4)
        """, "14\n20", "The first calculation adds 2 to 12. The second multiplies 5 by 4."),
    ),
    "loop-evaluation": (
        example("Visit a sequence with just one entry", "The iterable is evaluated when the loop starts. Each iteration then reads the next value.", """
            for value in [42]:
                print(value)
        """, "42", "There is only one item, so the body runs once."),
    ),
    "rest-bindings-and-missing-entries": (
        example("Keep the first value and collect the rest", "Place a rest binding at the end of a positional destructuring pattern.", """
            [first, ...rest] = [2, 3, 4]
            print(first)
            print(count(rest))
        """, "2\n2", "first gets the first item. rest is an array with the other two items."),
    ),
    "evaluation-rules": (
        example("Observe the order of two calls", "Both operands of this addition are evaluated, from left to right.", """
            func mark(value):
                print(value)
                return value

            print(mark(2) + mark(3))
        """, "2\n3\n5", "The first call prints 2, the second prints 3, and the outer print displays their sum."),
    ),
    "garbage-collection-and-native-ownership": (
        example("Observe a live value with a weak reference",
                "A weak reference lets you ask for an object without keeping it alive by itself. Keep an ordinary binding while you need the object.",
                """
                use runtime
                item = {name = 'Ada'}
                weak_item = runtime.weak(item)
                print(weak_item().name)
                """, "Ada", "item still refers to the dictionary, so the weak reference can retrieve it. The time when an unreachable object is collected is not guaranteed."),
    ),
    "ownership-and-call-boundaries": (
        example("Allocate and release a native buffer",
                "Memory allocated through ffi.alloc belongs to the caller. Release it once when native code no longer needs the pointer.",
                """
                use ffi
                buffer = ffi.alloc(4)
                try:
                    print(type(buffer) == ptr)
                finally:
                    ffi.free(buffer)
                """, "true", "The result is a native pointer. Release it even if a later operation raises."),
    ),
    "common-runtime-errors": (
        example("Handle a division error",
                "When an input is allowed to be zero, check it or handle the error near the operation that needs it.",
                """
                divisor = 0
                try:
                    print(10 / divisor)
                catch problem:
                    print('cannot divide by zero')
                """, "cannot divide by zero", "The division raises before print runs. Atom enters the catch block."),
    ),
    "common-programming-mistakes": (
        example("Keep a stored null distinct from a missing key",
                "Looking up either situation can produce null. Use collection.contains when the distinction matters.",
                """
                use collection
                settings = {theme = null}
                print(collection.contains(settings, 'theme'))
                print(collection.contains(settings, 'volume'))
                """, "true\nfalse", "The theme key exists with a null value. The volume key is absent."),
    ),
}

LESSONS.update({
    "get": (
        example("Read an array position", "Use a zero-based index to read an item at a known position.", """
            scores = [8, 12]
            print(get(scores, 1))
        """, "12", "Index 1 selects the second item."),
        example("Read a dictionary key", "Supply the field name rather than its position.", """
            player = {name = 'Ada'}
            print(get(player, 'name'))
        """, "Ada", "The lookup matches the name key."),
        example("Provide a fallback for a missing key", "Give get() a third argument when a missing key needs a default.", """
            settings = {theme = null}
            print(get(settings, 'volume', 70))
            print(get(settings, 'theme', 'dark') == null)
        """, "70\ntrue", "The fallback applies to an absent key. The stored null is returned as it is."),
        example("Read a character from text", "For text, an index selects one Unicode scalar.", """
            print(get('éclair', 0))
        """, "é", "The first character occupies more than one UTF-8 byte. It still takes a single text index."),
        example("Read a packed field", "Get a view of the first record, then read its x field.", """
            points = create({x = f32}, 2)
            points[0].x = 4
            first = get(points, 0)
            print(get(first, 'x'))
        """, "4", "The record returned by get() shares the packed array's storage."),
    ),
    "set": (
        example("Update an array slot", "Set an index that already exists.", """
            items = [3]
            set(items, 0, 8)
            print(items[0])
        """, "8", "The array is modified in place. Use add() to insert instead."),
        example("Store a new key", "Give set() a dictionary, a key, and a value.", """
            values = {}
            set(values, 'name', 'Ada')
            print(values.name)
        """, "Ada", "The dictionary now contains the name key."),
        example("Write into a packed byte slot", "A packed slot keeps its declared representation.", """
            bytes = create(u8, 1)
            set(bytes, 0, 42)
            print(type(bytes[0]) == u8)
        """, "true", "The stored value is converted to u8. Conversion fails if it does not fit."),
    ),
    "add": (
        example("Append to an array", "Pass the target array and a value to put at the end.", """
            scores = [8]
            add(scores, 12)
            print(scores[1])
        """, "12", "The new value is the second item."),
        example("Insert at a position", "Pass an array index as the second argument and the new value as the third.", """
            scores = [8, 15]
            add(scores, 1, 12)
            print(scores[1], scores[2])
        """, "12 15", "The old item at index 1 moves one position to the right."),
        example("Store a dictionary entry", "The three-argument form accepts a dictionary key.", """
            player = {name = 'Ada'}
            add(player, 'score', 10)
            print(player.score)
        """, "10", "The new key and value are stored in player."),
        example("Join two pieces of text", "For two text values, add() returns a new string.", """
            print(add('Hello, ', 'Ada'))
        """, "Hello, Ada", "The result is the combined text. The input values are unchanged."),
    ),
    "copy": (
        example("Change a shallow copy", "Copy an array before changing one top-level slot.", """
            original = [4]
            duplicate = copy(original)
            duplicate[0] = 9
            print(original[0])
        """, "4", "The new array has its own slots."),
        example("Copy nested data independently", "Pass true to recursively copy the nested collections.", """
            original = {player = {score = 4}}
            duplicate = copy(original, true)
            duplicate.player.score = 9
            print(original.player.score)
        """, "4", "The nested player is copied too. A shallow copy would still share it."),
    ),
    "read": (
        example("Read a file by path", "Passing a path lets the runtime open and close the file internally.", """
            use fs
            path = fs.temporary_file()
            try:
                write(path, 'Atom')
                print(read(path))
            finally:
                fs.remove(path)
        """, "Atom", "read() returns the file text. The finally block removes the temporary file."),
        example("Read one message from a channel", "When given a channel, read() receives the next message.", """
            use task
            queue = task.channel(1)
            try:
                task.send(queue, 7)
                print(read(queue))
            finally:
                task.close(queue)
        """, "7", "The returned value is the message, not a record containing it."),
    ),
    "write": (
        example("Write text to a file path", "Pass a path when you want the runtime to manage opening and closing.", """
            use fs
            path = fs.temporary_file()
            try:
                write(path, 'Atom')
                print(read(path))
            finally:
                fs.remove(path)
        """, "Atom", "Writing to the path replaces its contents."),
        example("Send a message through a channel", "When the destination is a channel, write() enqueues a copied value.", """
            use task
            queue = task.channel(1)
            try:
                write(queue, 7)
                print(read(queue))
            finally:
                task.close(queue)
        """, "7", "The reader receives the value sent through the queue."),
    ),
})

LIBRARY_LESSONS = {
    "collection.contains": (
        example("Check an array index", "For an array the question is whether the index exists, not whether that value appears in the array.", """
            use collection
            scores = [8, 12]
            print(collection.contains(scores, 1))
            print(collection.contains(scores, 12))
        """, "true\nfalse", "Index 1 exists. An array of two elements has no index 12."),
        example("Check a dictionary key with a null value", "Use contains when a missing key and a stored null need different treatment.", """
            use collection
            user = {nickname = null}
            print(collection.contains(user, 'nickname'))
        """, "true", "The nickname key is present, even though its value is null."),
    ),
    "binary.pack": (
        example("Pack one integer in big-endian order", "A byte order says which byte should come first.", """
            use binary
            bytes = binary.pack(u16, 258, 'big')
            print(binary.hex(bytes))
        """, "0102", "The two bytes are 01 and 02 in that order."),
        example("Pack a record", "Pass the same layout that describes the value you created.", """
            use binary
            layout = binary.layout({x = u8, y = u8})
            point = create(layout)
            point.x = 1
            point.y = 2
            print(binary.hex(binary.pack(layout, point)))
        """, "0102", "Each field occupies one byte in this layout."),
    ),
    "binary.unpack": (
        example("Read an integer from its bytes", "Tell Atom the expected type and the order used to write it.", """
            use binary
            bytes = binary.unhex('0102')
            print(binary.unpack(u16, bytes, 'big'))
        """, "258", "The big-endian bytes describe an unsigned 16-bit value."),
        example("Read a record from two bytes", "Provide a layout that accounts for the whole buffer.", """
            use binary
            layout = binary.layout({x = u8, y = u8})
            point = binary.unpack(layout, binary.unhex('0102'))
            print(point.x, point.y)
        """, "1 2", "The returned record has its own storage."),
    ),
    "binary.size": (
        example("Ask how much room a layout takes", "Pass a descriptor to calculate its byte size.", """
            use binary
            print(binary.size(u32))
        """, "4", "An unsigned 32-bit value occupies four bytes."),
        example("Measure populated packed storage", "Pass an existing buffer to measure its bytes.", """
            use binary
            bytes = create(u8, 5)
            print(binary.size(bytes))
        """, "5", "The five unsigned bytes take five bytes in memory."),
    ),
    "json.encode": (
        example("Encode one value", "JSON can hold a scalar such as an integer.", """
            use json
            print(json.encode(42))
        """, "42", "The output looks like a number, but encode() returned JSON text."),
        example("Encode a small object", "A dictionary makes a JSON object when its keys are text.", """
            use json
            print(json.encode({name = 'Ada'}))
        """, '{"name":"Ada"}', "The dictionary key and its text value become JSON strings."),
    ),
    "text.split": (
        example("Split on commas", "Use a literal separator to divide a string into fields.", """
            use text
            fields = text.split('Ada,Lin', ',')
            print(fields[0])
            print(fields[1])
        """, "Ada\nLin", "Each item contains the text between separators."),
        example("Recognize an empty field", "Two adjacent commas leave an empty item between them.", """
            use text
            fields = text.split('Ada,,Lin', ',')
            print(count(fields))
            print(fields[1] == '')
        """, "3\ntrue", "Atom keeps the empty middle field, so later fields stay in the expected positions."),
    ),
    "fs.open": (
        example("Open for reading", "Create a temporary file before opening it in the default reading mode.", """
            use fs
            path = fs.temporary_file()
            try:
                write(path, 'Atom')
                file = fs.open(path)
                try:
                    print(read(file))
                finally:
                    fs.close(file)
            finally:
                fs.remove(path)
        """, "Atom", "The default reads an existing file. Closing the handle does not delete the file."),
        example("Open for appending", "Use a to add bytes at the end of existing contents.", """
            use fs
            path = fs.temporary_file()
            try:
                write(path, 'Hello')
                file = fs.open(path, 'a')
                try:
                    write(file, ', Atom')
                finally:
                    fs.close(file)
                print(read(path))
            finally:
                fs.remove(path)
        """, "Hello, Atom", "Appending preserves the original text. A w-mode handle would instead truncate it."),
    ),
    "task.wait": (
        example("Wait for a worker result", "Start a worker and collect the value its function returns.", """
            use task
            func double(value):
                return value * 2

            print(task.wait(task.spawn(double, 4)))
        """, "8", "The caller waits until the worker returns its value."),
        example("Wait for a timer", "A timer finishes without a result value.", """
            use task
            print(task.wait(task.after(0)) == null)
        """, "true", "The completed timer yields null."),
    ),
}

LESSONS.update({
    "numbers-and-truthiness": (
        example("Compare zero with false and null", "Use the boolean type conversion to see how a value acts in a condition.", """
            print(convert(bool, 0))
            print(convert(bool, false))
            print(convert(bool, null))
        """, "true\nfalse\nfalse", "Zero is a number and is true in a condition. Only false and null count as false."),
    ),
    "indexing-slicing-and-iteration": (
        example("Choose a slice before looping", "Take the first two values and skip the rest.", """
            values = [5, 8, 13]
            for value in values[0..2]:
                print(value)
        """, "5\n8", "The loop sees the slice. The original still contains all three values."),
    ),
    "spreading-and-destructuring": (
        example("Copy a prefix into a new sequence", "Destructure the first item and collect the rest. Then use a spread to build a separate list.", """
            [first, ...tail] = [8, 12, 15]
            combined = [first, ...tail, 19]
            print(count(combined))
        """, "4", "The rest binding collects two items. The spread adds both of them to the new array."),
    ),
    "arithmetic-and-bitwise-operations": (
        example("Use a mask to keep selected bits", "Bitwise AND is useful when different parts of an integer store different information.", """
            print(0x2f & 0x0f)
        """, "15", "The mask keeps the lowest four bits. For ordinary arithmetic use the numeric operators."),
    ),
    "comparison-and-ranges": (
        example("Check the indices supplied by a range", "A range describes positions and a comparison checks a condition at a position.", """
            for index in 0..3:
                print(index == 2)
        """, "false\nfalse\ntrue", "Only the third visited index equals 2. The end of the range is excluded."),
    ),
    "short-circuiting-and-null-access": (
        example("Avoid looking up a field on an absent value", "Use optional access for the field and a fallback for the result.", """
            settings = null
            print(settings?.theme ?? 'light')
        """, "light", "The optional access yields null, which triggers the fallback."),
    ),
    "arguments-and-return-values": (
        example("Return a value from a function with defaults", "Choose a useful value when the caller omits the trailing input.", """
            func greet(name, salutation = 'Hello'):
                return '{salutation}, {name}!'

            print(greet('Ada'))
        """, "Hello, Ada!", "The call passes the name and uses the default salutation. The returned value is text."),
    ),
    "coroutines-and-workers": (
        example("Do a calculation on another thread", "The starting VM can wait for a result from the worker.", """
            use task

            func calculate(value):
                return value + 2

            print(task.wait(task.spawn(calculate, 5)))
        """, "7", "The worker runs calculate() in its own VM and returns a copy of the result."),
    ),
    "embedding-atom": (
        example("Use the script the host will evaluate",
                "An embedding host usually passes Atom source to the VM. Start with a script you can check at the command line before adding the C setup.",
                """
                print('Hello from Atom')
                """, "Hello from Atom", "In a host, the write callback receives this text instead of Atom writing to an assumed terminal."),
    ),
    "performance-guide": (
        example("Create a contiguous buffer",
                "When measuring a numeric workload, compare the representation you actually use. Here a packed array reserves space for four 64-bit floats.",
                """
                use binary
                values = create(f64, 4)
                print(binary.size(values))
                """, "32", "Four eight-byte slots occupy 32 bytes of packed storage. Profile the complete task before changing representations."),
    ),
})

LIBRARY_LESSONS.update({
    "math.abs": (
        example("Find the size of an offset", "A negative offset still has a positive distance from zero.", """
            use math
            print(math.abs(-4))
        """, "4", "The result is a floating-point value with magnitude 4."),
    ),
    "math.clamp": (
        example("Keep a level within its allowed range", "Give the value, the minimum, and the maximum.", """
            use math
            print(math.clamp(12, 0, 10))
            print(math.clamp(7, 0, 10))
        """, "10\n7", "The first value is above the maximum. The second value is already within the range."),
    ),
    "binary.unhex": (
        example("Decode two hex digits", "Give unhex hexadecimal text when you need the underlying bytes.", """
            use binary
            print(binary.text(binary.unhex('41')))
        """, "A", "The hex pair 41 represents the byte for A."),
        example("Decode a packed ASCII input", "Use a byte buffer when the hexadecimal digits came from binary input.", """
            use binary
            text_bytes = binary.utf8('41')
            print(binary.text(binary.unhex(text_bytes)))
        """, "A", "unhex reads the ASCII digits from the buffer and returns the same decoded byte."),
    ),
    "task.read": (
        example("Read text on a background task", "Start the read, then wait for the result when you need it.", """
            use fs
            use task
            path = fs.temporary_file()
            try:
                write(path, 'Atom')
                print(task.wait(task.read(path)))
            finally:
                fs.remove(path)
        """, "Atom", "The default mode returns text."),
        example("Read bytes on a background task", "Use binary mode when the file should be treated as bytes.", """
            use binary
            use fs
            use task
            path = fs.temporary_file()
            try:
                write(path, 'A')
                print(binary.hex(task.wait(task.read(path, 'rb'))))
            finally:
                fs.remove(path)
        """, "41", "The read returns a byte span. Here its ASCII byte is displayed in hexadecimal."),
    ),
    "crypto.hash": (
        example("Hash a text value", "Hashing computes a fixed-size digest. SHA-256 produces 32 bytes.", """
            use crypto
            print(count(crypto.hash('sha256', 'Atom')))
        """, "32", "The returned packed buffer contains the digest bytes."),
        example("Hash packed bytes", "Hash an existing buffer without first decoding it as text.", """
            use binary
            use crypto
            bytes = binary.utf8('Atom')
            print(count(crypto.hash('sha256', bytes)))
        """, "32", "The algorithm hashes the supplied bytes and produces the same digest length."),
    ),
    "crypto.verify": (
        example("Compare two text values", "Use verify when comparing a received authentication value with an expected one.", """
            use crypto
            print(crypto.verify('match', 'match'))
        """, "true", "The text values have the same bytes."),
        example("Compare packed bytes", "A digest or tag is often already stored in binary form.", """
            use binary
            use crypto
            first = binary.unhex('0102')
            second = binary.unhex('0103')
            print(crypto.verify(first, second))
        """, "false", "The two buffers differ in their last byte."),
    ),
    "archive.compress": (
        example("Compress and recover text", "Compression yields bytes. Decode them as text only after decompression.", """
            use archive
            use binary
            compressed = archive.compress('Atom')
            print(binary.text(archive.decompress(compressed)))
        """, "Atom", "The round trip recovers the input text."),
        example("Compress an existing byte buffer", "Packed data can be compressed without treating it as text.", """
            use archive
            use binary
            source = binary.unhex('00ff')
            compressed = archive.compress(source)
            print(binary.hex(archive.decompress(compressed)))
        """, "00ff", "The two original bytes are recovered, including ff."),
    ),
})
