"""Small module imported by the MicroPython boot acceptance test."""


def sum_of_squares(limit):
    result = 0
    for value in range(1, limit + 1):
        result += value * value
    return result
