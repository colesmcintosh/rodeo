# Check a token budget

Compare a usage record against a nonnegative token limit before scheduling more
work. The typed decoder reads only `input_tokens` and `output_tokens`. Checking
each count against the available balance avoids adding two potentially large integers.

Run from this directory with Rodeo v0.1.1.

```sh
rodeo rope --json main.rodeo
rodeo ride main.rodeo -- 1000 usage.json
```

Expected stdout (exit 0, [golden](accepted.out))

```json
{"remaining":100,"accepted":true}
```

The fixture uses 900 tokens. A limit of 900 passes with zero remaining.
Try one token less.

```sh
rodeo ride main.rodeo -- 899 usage.json
```

Expected stdout (exit 1, [golden](rejected.out))

```json
{"remaining":0,"accepted":false}
```

The message `error: token budget exceeded` goes to stderr. Check `accepted`
to distinguish an exhausted budget from an overrun. Invalid input, including
negative counts, fails before printing a report.
