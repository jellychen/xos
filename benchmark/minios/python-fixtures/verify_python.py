"""Exercise script loading, a sibling import and filesystem I/O in the guest."""

from minios_math import sum_of_squares


with open("/python-result", "w") as output:
    output.write("MiniOS Python\n")
with open("/python-result", "r") as source:
    assert source.read() == "MiniOS Python\n"

print("python script, module and files:", sum_of_squares(9))
