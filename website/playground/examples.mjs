export const examples = {
  "Hello, Atom": `// Run a loop and interpolate a value into a string.
names = ['Ada', 'Lin', '世界']
for name in names:
    print('Hello, {name}!')
`,
  "Packed records": `use binary

points = create({x = f64, y = f64}, 3)
for i, point in points:
    point.x = i * 1.5
    point.y = i * 2.0

print('Record size:', binary.size({x = f64, y = f64}))
for point in points:
    print(point.x, point.y)
`,
  "JSON and Unicode": `use json
use text

data = {name = 'café', count = 9007199254740993}
encoded = json.encode(data)
print(encoded)
print(text.upper(json.decode(encoded).name))
`,
  "Coroutines": `use task

func numbers():
    for n in 1..5:
        yield n * n

squares = create(coroutine, numbers)
for i in 1..5:
    print(task.resume(squares))
`,
};
