import AppKit
@main struct RecordingTransitionTests {
    static func main(){
        _ = NSApplication.shared
        let session=SelectionSession(snapshots:[],started:now(),mode:.region,candidates:[])
        var closed=false,requested=0
        session.onFinish={_ in
            precondition(!session.restoresPreviousApplication)
            closed=true
        }
        session.onRecord={region in
            precondition(closed && region == nil)
            requested+=1
        }
        session.perform(NSSelectorFromString("recordMode"))
        session.perform(NSSelectorFromString("recordMode"))
        precondition(closed && requested==0)
        let deadline=Date().addingTimeInterval(2)
        while requested==0 && Date()<deadline{RunLoop.current.run(until:Date().addingTimeInterval(0.01))}
        precondition(requested==1)
        let cancel=SelectionSession(snapshots:[],started:now(),mode:.region,candidates:[])
        precondition(cancel.restoresPreviousApplication)
        cancel.cancel()
        print("PASS recording handoff: overlay closes first, previous app is not activated, one deferred recorder callback; cancellation retains focus restoration")
    }
}
