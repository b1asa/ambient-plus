package hmgapi.hook;
/** Off-car stand-in, shaped like HMG-API's (and Xposed's). */
public abstract class MethodHook {
    protected void beforeHookedMethod(Param param) throws Throwable {}
    protected void afterHookedMethod(Param param) throws Throwable {}
    /** tests: run the before callback as HMG-API would */
    public void before(Param p) throws Throwable { beforeHookedMethod(p); }
    public static final class Param {
        public final Object thisObject;
        public final Object[] args;
        public boolean resultSet;
        public Param(Object thisObject, Object[] args) { this.thisObject = thisObject; this.args = args; }
        public void setResult(Object r) { resultSet = true; }
        public void setThrowable(Throwable t) { resultSet = true; }
    }
}
