import sys, numpy as np
a = np.fromfile(sys.argv[1], np.float32); b = np.fromfile(sys.argv[2], np.float32)
n = min(len(a), len(b)); a, b = a[:n], b[:n]
err = np.abs(a - b)
print(f"samples {n//2}  rms js {np.sqrt(np.mean(b**2)):.4f}  rms c++ {np.sqrt(np.mean(a**2)):.4f}  max diff {err.max():.2e}  first diff>1e-4 at {np.argmax(err>1e-4)//2 if (err>1e-4).any() else 'none'}")
