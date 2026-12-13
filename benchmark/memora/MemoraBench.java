import java.lang.invoke.MethodHandles;
import java.lang.invoke.VarHandle;
import java.lang.management.GarbageCollectorMXBean;
import java.lang.management.ManagementFactory;
import java.lang.ref.Reference;
import java.util.Arrays;
import java.util.Locale;
import java.util.concurrent.atomic.AtomicReference;

/** Runs checked allocation, publication and full-collection comparisons with a warmed JVM. */
public final class MemoraBench {
    private static final class Value {
        long a, b, c, d;

        Value(long seed) {
            set(seed);
        }

        void set(long seed) {
            a = seed;
            b = seed + 1;
            c = seed + 2;
            d = seed + 3;
        }
    }

    private static final class Node {
        final long value;
        Node next, back;

        Node(long value) {
            this.value = value;
        }
    }

    private static final VarHandle NEXT;

    static {
        try {
            NEXT = MethodHandles.lookup().findVarHandle(Node.class, "next", Node.class);
        } catch (ReflectiveOperationException error) {
            throw new ExceptionInInitializerError(error);
        }
    }

    private static long collections() {
        long total = 0;
        for (GarbageCollectorMXBean bean : ManagementFactory.getGarbageCollectorMXBeans()) {
            total += Math.max(0, bean.getCollectionCount());
        }
        return total;
    }

    private static long allocate(int width, int rounds, boolean reuse) {
        Value[] values = new Value[width];
        long elapsed = 0;
        for (int round = 0; round < rounds; ++round) {
            long start = System.nanoTime();
            if (round == 0 || !reuse) {
                for (int i = 0; i < width; ++i) {
                    values[i] = new Value(round + i + 1);
                }
            } else {
                for (int i = 0; i < width; ++i) {
                    values[i].set(round + i + 1);
                }
            }
            elapsed += System.nanoTime() - start;
            for (int i = 0; i < width; ++i) {
                Value v = values[i];
                if (v.a != round + i + 1 || v.b != round + i + 2 || v.c != round + i + 3 || v.d != round + i + 4) {
                    throw new AssertionError("payload");
                }
            }
            if (!reuse || round + 1 == rounds) {
                Arrays.fill(values, null);
            }
        }
        Reference.reachabilityFence(values);
        return elapsed;
    }

    private static void publish(int count, int retained, Node shared) {
        Node[] roots = new Node[shared == null ? retained : 1];
        for (int i = 0; i < roots.length; ++i) {
            roots[i] = shared == null ? new Node(i) : shared;
        }
        long sum = 0;
        for (int i = 1; i <= count; ++i) {
            Node root = roots[i & (roots.length - 1)];
            NEXT.setRelease(root, new Node(shared == null ? i : 1));
            sum += ((Node) NEXT.getAcquire(root)).value;
        }
        Reference.reachabilityFence(roots);
        long expected = shared == null ? (long) count * (count + 1L) / 2 : count;
        if (sum != expected) {
            throw new AssertionError("publication checksum");
        }
    }

    private static long workers(String mode, int threads, int a, int b) throws InterruptedException {
        final Node shared = mode.equals("graph") && b == 0 ? new Node(0) : null;
        final long[] costs = new long[threads];
        final Thread[] jobs = new Thread[threads];
        final AtomicReference<Throwable> failure = new AtomicReference<>();
        for (int i = 0; i < threads; ++i) {
            int index = i;
            jobs[i] = new Thread(() -> {
                if (mode.equals("graph")) {
                    publish(a, b, shared);
                } else {
                    costs[index] = allocate(a, b, mode.equals("reuse"));
                }
            });
            jobs[i].setUncaughtExceptionHandler((thread, error) -> failure.set(error));
            jobs[i].start();
        }
        for (Thread job : jobs) {
            job.join();
        }
        if (failure.get() != null) {
            throw new AssertionError(failure.get());
        }
        long cost = 0;
        for (long sample : costs) {
            cost += sample;
        }
        return cost;
    }

    private static void mark(int count, int depth, int rounds) {
        Node[] roots = new Node[count];
        for (int i = 0; i < count; ++i) {
            roots[i] = new Node(i);
        }
        for (int i = 0; i < count; ++i) {
            Node tail = roots[i];
            for (int j = 1; j < depth; ++j) {
                tail.next = new Node(i + j);
                tail = tail.next;
                tail.back = roots[i];
            }
        }
        System.gc();
        System.gc();
        long initial = collections();
        long start = System.nanoTime();
        for (int i = 0; i < rounds; ++i) {
            System.gc();
        }
        long elapsed = System.nanoTime() - start;
        long cycles = collections() - initial;
        if (cycles < rounds) {
            throw new AssertionError("explicit collections disabled");
        }
        for (int i = 0; i < count; ++i) {
            Node node = roots[i];
            for (int j = 1; j < depth; ++j) {
                node = node.next;
                if (node.value != i + j || node.back != roots[i]) {
                    throw new AssertionError("corrupted graph");
                }
            }
            if (node.next != null) {
                throw new AssertionError("unexpected edge");
            }
        }
        Reference.reachabilityFence(roots);
        System.out.printf(Locale.ROOT, "%.9f %d 0 0%n", elapsed / 1e9, cycles);
    }

    public static void main(String[] args) throws InterruptedException {
        String mode = args[0];
        int threads = Integer.parseInt(args[1]);
        int a = Integer.parseInt(args[2]);
        int b = Integer.parseInt(args[3]);
        collections();
        if (mode.equals("mark")) {
            mark(threads, a, b);
            return;
        }
        boolean graph = mode.equals("graph");
        for (int i = 0; i < 3; ++i) {
            workers(mode, threads, graph ? Math.min(a, 300000) : a,
                    graph ? b : Math.min(b, Math.max(1, 524288 / a)));
            System.gc();
        }
        long initial = collections();
        long start = System.nanoTime();
        long nanos = workers(mode, threads, a, b);
        System.gc();
        long elapsed = System.nanoTime() - start;
        long cycles = collections() - initial;
        if (cycles == 0) {
            throw new AssertionError("missing final collection");
        }
        if (graph) {
            System.out.printf(Locale.ROOT, "%.9f %d 0 0%n", elapsed / 1e9, cycles);
        } else {
            System.out.printf(Locale.ROOT, "%.9f %.9f %d%n", elapsed / 1e9, nanos / 1e9, cycles);
        }
    }
}
