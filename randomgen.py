import random, time, sys

if len(sys.argv) != 2:
    print(f'usage: {sys.argv[0]} <number_count>')
    exit(1)

number_count = int(sys.argv[1])

random.seed(time.time())

for i in range(number_count):
    x = random.randint(1, 10000) 
    if i > 0:
        print(', ', end='')
    print(x, end='')
print('')
