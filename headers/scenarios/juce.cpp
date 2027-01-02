// The same as juce.steps, by hand: texts and trees with a listener, components drawn into a picture without a window, and a processor in JUCE's own graph.
#include <cstdio>
#include <cstring>
#include <juce_audio_processors_headless/juce_audio_processors_headless.h>
#include <juce_gui_basics/juce_gui_basics.h>

static void print(long long n) { std::printf("%lld\n", n); }
template <class T, class Bits> static void bits(T x) {
    Bits n;
    std::memcpy(&n, &x, sizeof n);
    std::printf("%016llx\n", static_cast<unsigned long long>(n));
}
static void text(const juce::String& s) { std::printf("%s\n", s.toRawUTF8()); }

struct Watch : juce::ValueTree::Listener {
    void valueTreePropertyChanged(juce::ValueTree& tree, const juce::Identifier& name) override {
        text(name.toString());
        print(tree.getNumProperties());
    }
    void valueTreeChildAdded(juce::ValueTree&, juce::ValueTree& child) override { text(child.getType().toString()); }
};
struct Moved : juce::Slider::Listener {
    void sliderValueChanged(juce::Slider* slider) override { bits<double, unsigned long long>(slider->getValue()); }
};
struct Panel : juce::Component {
    void paint(juce::Graphics& g) override {
        print(getWidth());
        g.fillAll(juce::Colour(0xff203040));
        g.setColour(juce::Colour(0xffff8000));
        g.fillRect(4, 4, 20, 10);
        g.fillEllipse(30.5f, 4.25f, 24, 18);
        g.drawLine(2, 2, 60, 40, 1.5f);
        g.drawText("Gain", 4, 26, 50, 16, juce::Justification::centredLeft, true);
    }
    void resized() override { print(getHeight()); }
};
struct Flat : juce::Button {
    Flat() : juce::Button("flat") {}
    void paintButton(juce::Graphics& g, bool, bool) override {
        print(getToggleState());
        g.setColour(juce::Colour(0xff00ff00));
        g.fillRect(0, 0, 8, 8);
    }
};
struct Heard : juce::AudioProcessorParameter::Listener {
    void parameterValueChanged(int index, float value) override {
        print(index);
        bits<float, unsigned>(value);
    }
    void parameterGestureChanged(int, bool) override {}
};
struct Gain : juce::AudioProcessor {
    juce::AudioParameterFloat* amount;
    Gain() { addParameter(amount = new juce::AudioParameterFloat(juce::ParameterID("gain", 1), "Gain", juce::NormalisableRange<float>(0, 2), 1)); }
    const juce::String getName() const override { return "Gain"; }
    void prepareToPlay(double rate, int block) override {
        bits<double, unsigned long long>(rate);
        print(block);
    }
    void releaseResources() override {}
    using juce::AudioProcessor::processBlock;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override {
        print(buffer.getNumSamples());
        print(midi.getNumEvents());
        buffer.applyGain(amount->get());
    }
    double getTailLengthSeconds() const override { return 0.5; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return "one"; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& to) override {
        const float value = amount->get();
        to.append(&value, sizeof value);
    }
    void setStateInformation(const void* from, int size) override {
        print(size);
        amount->setValueNotifyingHost(*static_cast<const float*>(from));
    }
};

int main() {
    juce::initialiseJuce_GUI();
    {
        juce::String name("bolts");
        name += " of steel";
        print(name.length());
        print(name.indexOf("steel"));
        text(name.toUpperCase());
        const juce::String sized = juce::String::fromUTF8("Gr\xc3\xb6\xc3\x9f" "e");
        print(sized.length());
        text(sized + name);

        const juce::var read = juce::JSON::parse("{\"bolts\": [1, 2.5, \"steel\"], \"on\": true}");
        const juce::var& bolts = read["bolts"];
        print(bolts.size());
        bits<double, unsigned long long>(static_cast<double>(bolts[1]));
        text(bolts[2].toString());
        text(juce::JSON::toString(read, true, 15));

        juce::ValueTree stock("stock");
        Watch watch;
        stock.addListener(&watch);
        stock.setProperty("count", 42, nullptr);
        stock.setProperty("name", name, nullptr);
        stock.setProperty("weight", 2.5, nullptr);
        stock.appendChild(juce::ValueTree("shelf"), nullptr);
        print(static_cast<int>(stock.getProperty("count")));
        const juce::String xml = stock.toXmlString(juce::XmlElement::TextFormat().singleLine());
        text(xml);
        const juce::ValueTree again = juce::ValueTree::fromXml(xml);
        print(again.getNumChildren());
        bits<double, unsigned long long>(static_cast<double>(again.getProperty("weight")));
        stock.removeListener(&watch);
        stock.removeProperty("name", nullptr);
        print(stock.getNumProperties());
    }
    {
        Panel panel;
        juce::Slider slider;
        Moved moved;
        slider.addListener(&moved);
        slider.setRange(0, 10, 0.5);
        slider.setValue(7.3, juce::sendNotificationSync);
        slider.setBounds(4, 44, 56, 16);
        panel.addAndMakeVisible(slider);
        Flat one, two; // in a group of which one can be on: JUCE asks each component beside it whether it is a button
        for (Flat* b : {&one, &two}) {
            b->setBounds(b == &one ? 44 : 54, 24, 8, 8);
            panel.addAndMakeVisible(*b);
            b->setRadioGroupId(7, juce::dontSendNotification);
            b->setToggleState(true, juce::dontSendNotification);
        }
        print(one.getToggleState());
        print(two.getToggleState());
        panel.setSize(64, 64);
        juce::SoftwareImageType software;
        juce::Image image(juce::Image::ARGB, 64, 64, true, software);
        {
            juce::Graphics g(image);
            panel.paintEntireComponent(g, false);
        }
        print(image.getPixelAt(10, 10).getARGB());
        print(image.getPixelAt(0, 63).getARGB());
        const juce::Image::BitmapData data(image, juce::Image::BitmapData::readOnly);
        long long sum = 0;
        for (int i = 0; i < 64 * 64; ++i) sum += reinterpret_cast<const unsigned*>(data.data)[i];
        print(sum);
        slider.removeListener(&moved);
    }
    {
        typedef juce::AudioProcessorGraph Graph;
        typedef Graph::AudioGraphIOProcessor End;
        Graph graph;
        graph.setPlayConfigDetails(2, 2, 48000, 16);
        Gain* const gain = new Gain;
        gain->setPlayConfigDetails(2, 2, 48000, 16);
        Heard heard;
        gain->amount->addListener(&heard);
        const Graph::Node::Ptr in = graph.addNode(std::unique_ptr<juce::AudioProcessor>(new End(End::audioInputNode)));
        const Graph::Node::Ptr out = graph.addNode(std::unique_ptr<juce::AudioProcessor>(new End(End::audioOutputNode)));
        const Graph::Node::Ptr notes = graph.addNode(std::unique_ptr<juce::AudioProcessor>(new End(End::midiInputNode)));
        const Graph::Node::Ptr middle = graph.addNode(std::unique_ptr<juce::AudioProcessor>(gain));
        text(middle->getProcessor()->getName());
        for (int c = 0; c < 2; ++c) {
            print(graph.addConnection({{in->nodeID, c}, {middle->nodeID, c}}));
            print(graph.addConnection({{middle->nodeID, c}, {out->nodeID, c}}));
        }
        print(graph.addConnection({{notes->nodeID, Graph::midiChannelIndex}, {middle->nodeID, Graph::midiChannelIndex}}));
        graph.prepareToPlay(48000, 16);

        juce::AudioBuffer<float> buffer(2, 16);
        buffer.clear();
        for (int i = 0; i < 16; ++i) buffer.setSample(0, i, 0.5f);
        buffer.setSample(1, 3, -0.75f);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, 0.5f), 3);
        gain->amount->setValueNotifyingHost(0.25f);
        graph.processBlock(buffer, midi);
        bits<float, unsigned>(buffer.getSample(0, 15));
        bits<float, unsigned>(buffer.getMagnitude(1, 0, 16));
        bits<float, unsigned>(buffer.getRMSLevel(0, 0, 16));

        juce::MemoryBlock state;
        juce::AudioProcessor& host = *gain;
        host.getStateInformation(state);
        print(static_cast<long long>(state.getSize()));
        host.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        graph.processBlock(buffer, midi);
        bits<float, unsigned>(buffer.getSample(0, 15));
        bits<double, unsigned long long>(host.getTailLengthSeconds());
        graph.releaseResources();
    }
    juce::shutdownJuce_GUI();
}
