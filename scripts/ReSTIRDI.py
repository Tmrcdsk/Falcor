from falcor import *

def render_graph_ReSTIRDI():
    g = RenderGraph("ReSTIRDI")
    g.addPass(createPass("GBufferPass"), "GBufferPass")
    g.addPass(createPass("InitialCandidatePass"), "InitialCandidatePass")
    g.addPass(createPass("TemporalResamplingPass"), "TemporalResamplingPass")
    g.addPass(createPass("SpatialResamplingPass"), "SpatialResamplingPass")
    g.addPass(createPass("FinalShadingPass"), "FinalShadingPass")

    g.addEdge("GBufferPass.output", "InitialCandidatePass.input")
    g.addEdge("InitialCandidatePass.output", "TemporalResamplingPass.input")
    g.addEdge("TemporalResamplingPass.output", "SpatialResamplingPass.input")
    g.addEdge("SpatialResamplingPass.output", "FinalShadingPass.input")

    g.markOutput("GBufferPass.output")
    g.markOutput("InitialCandidatePass.output")
    g.markOutput("TemporalResamplingPass.output")
    g.markOutput("SpatialResamplingPass.output")
    g.markOutput("FinalShadingPass.output")
    return g

ReSTIRGraph = render_graph_ReSTIRDI()
try: m.addGraph(ReSTIRGraph)
except NameError: None

m.loadScene("../media/Arcade/Arcade.pyscene")
